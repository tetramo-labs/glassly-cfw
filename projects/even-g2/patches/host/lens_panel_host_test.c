#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfw_context.h"
#undef FW_MS_TICK
static uint32_t g_now;
#define FW_MS_TICK g_now
#include "message_transport.h"

#define PANEL_W 640u
#define PANEL_H 480u
#define PANEL_STRIDE (PANEL_W / 2u)
#define PANEL_BYTES (PANEL_STRIDE * PANEL_H)

static customCfwContext g_ctx;
static customCfwContext *peekCustomCfwContext(void) { return &g_ctx; }
static customCfwContext *getCustomCfwContext(void) { return &g_ctx; }

static uint32_t g_side;
static uint32_t stub_side(void) { return g_side; }
#define FW_SIDE stub_side

static int g_state, g_offs, g_ons, g_off_result;
static int stub_state(void) { return g_state; }
static int stub_off(void) {
    g_offs++;
    if (g_off_result == 0) g_state = 0;
    return g_off_result;
}
static int stub_on(void) {
    g_ons++;
    g_state = 1;
    return 0;
}
static uint8_t g_sent[32];
static unsigned g_sent_len, g_sends;
static int stub_send(int type, int sid, unsigned char *buf, unsigned len) {
    assert(type == 1 && sid == 9 && len <= sizeof g_sent);
    memcpy(g_sent, buf, len);
    g_sent_len = len;
    g_sends++;
    return 0;
}
#define LENS_HOST_TEST
#define LENS_FW_PANEL_ON stub_on
#define LENS_FW_PANEL_OFF stub_off
#define LENS_FW_PANEL_STATE stub_state
#define LENS_FW_SEND stub_send

static int g_timer_news, g_timer_starts;
static uint32_t g_timer_ms;
static void *g_timer_arg;
static uint32_t stub_timer_new(void *cb, uint32_t type, void *arg, void *attr) {
    (void)cb; (void)type; (void)attr;
    g_timer_news++;
    g_timer_arg = arg;
    return 0x1e45;
}
static int stub_timer_start(uint32_t handle, uint32_t ms) {
    assert(handle == 0x1e45);
    g_timer_starts++;
    g_timer_ms = ms;
    return 0;
}
#define FW_TIMER_NEW stub_timer_new
#define FW_TIMER_START stub_timer_start

static uint8_t g_fb[PANEL_BYTES], g_shadow[PANEL_BYTES];
static uint8_t *g_fb_ptr = g_fb;
#define FW_DISPLAY_FB g_fb_ptr
static int g_flushes;
static uint32_t g_flush_len;
static void stub_flush(void *desc) {
    uint32_t *d = (uint32_t *)desc;
    g_flushes++;
    g_flush_len = d[1];
}
#define FW_FLUSH stub_flush

static int g_renders, g_copied, g_reaps;
static void cfw_scene_render_if_due(customCfwContext *ctx, uint8_t *fb) {
    assert(ctx == &g_ctx && fb == g_shadow);
    g_renders++;
}
static void cfw_stab_copied(customCfwContext *ctx, const uint8_t *shadow) {
    assert(ctx == &g_ctx && shadow == g_shadow);
    g_copied++;
}
static void cfw_cache_reap(customCfwContext *ctx) {
    assert(ctx == &g_ctx);
    g_reaps++;
    ctx->cache_lost = 0;
}

#include "../lens_panel.c"

static void fresh(uint32_t side) {
    memset(&g_ctx, 0, sizeof g_ctx);
    g_ctx.magic = CFW_CTX_MAGIC;
    g_now = 200000;
    g_side = side;
    g_state = 1;
    g_offs = g_ons = g_off_result = 0;
    g_sends = 0;
    g_timer_news = g_timer_starts = 0;
    g_flushes = 0;
    g_renders = g_copied = g_reaps = 0;
    memset(g_fb, 0x77, sizeof g_fb);
    memset(g_shadow, 0x55, sizeof g_shadow);
}

static void control(uint8_t op, int mask) {
    uint8_t m[5] = {'L', 'P', 1, op, (uint8_t)mask};
    lens_panel_apply_control(m, mask < 0 ? 4u : 5u);
}

static const uint8_t *status(void) {
    assert(g_sent_len == 16);
    assert(g_sent[4] == 0xca && g_sent[5] == 0x08 && g_sent[6] == 9);
    assert(g_sent[7] == 'L' && g_sent[8] == 'P' && g_sent[9] == 1);
    return g_sent + 10;
}

static void tick(void) {
    assert(g_ctx.lens.ticking);
    lens_tick(g_timer_arg);
}

static int fb_is(uint8_t v) {
    for (unsigned i = 0; i < PANEL_BYTES; i++)
        if (g_fb[i] != v) return 0;
    return 1;
}

static void queue_frame(void) {
    g_ctx.direct_pending = 1;
    g_ctx.direct_shadow = g_shadow;
    g_ctx.gate_held = 1;
    g_ctx.direct_dirty_top = 10;
    g_ctx.direct_dirty_bot = 20;
}

static void test_right_lens_goes_dark_and_powers_down(void) {
    fresh(1);
    control(1, 2);
    const uint8_t *s = status();
    assert(g_ctx.lens.dark && g_ctx.lens.mask == 2);
    assert(g_offs == 1 && g_state == 0 && g_ctx.lens.powered_down);
    assert(s[0] == (0x01 | 0x02 | 0x04 | 0x10) && s[1] == 1 && s[2] == 2 && s[3] == 0 && s[4] == 1 && s[5] == 0);
    assert(g_timer_news == 1 && g_timer_starts == 1 && g_timer_ms == 1000 && g_timer_arg == &g_ctx);

    queue_frame();
    cfw_lens_dark_copy(&g_ctx);
    assert(g_renders == 1 && g_copied == 1);
    assert(!g_ctx.direct_pending && g_ctx.direct_shadow == 0 && !g_ctx.gate_held && g_ctx.direct_dirty_bot == 0);
    assert(g_ctx.direct_active == 1);
    assert(fb_is(0) && g_flushes == 1 && g_flush_len == PANEL_BYTES && g_ctx.lens.blank);

    memset(g_fb, 0x33, sizeof g_fb);
    queue_frame();
    cfw_lens_dark_copy(&g_ctx);
    assert(fb_is(0x33) && g_flushes == 1 && g_renders == 2);

    g_ctx.cache_lost = 1;
    cfw_lens_dark_copy(&g_ctx);
    assert(g_reaps == 1 && g_renders == 2);
}

static void test_stock_power_up_is_taken_back(void) {
    fresh(1);
    control(1, 2);
    assert(g_offs == 1);
    g_state = 1;
    g_now += 1000;
    tick();
    assert(g_offs == 1 && g_ctx.lens.ticking && g_timer_starts == 2);
    g_now += 1000;
    tick();
    assert(g_offs == 2 && g_state == 0 && g_ctx.lens.downs == 2);
    g_now += 1000;
    tick();
    assert(g_offs == 2);

    g_off_result = -1;
    g_state = 1;
    g_now += 2000;
    tick();
    assert(g_offs == 3 && g_state == 1 && g_ctx.lens.downs == 2);
}

static void test_display_lease_after_tick_reset_and_wrap(void) {
    assert(!cfw_display_lease_live(0u, UINT32_MAX));
    assert(!cfw_display_lease_live(172890000u, 120000u));
    assert(!cfw_display_lease_live(190001u, 100000u));
    assert(cfw_display_lease_live(190000u, 100000u));
    assert(cfw_display_lease_live(89999u, UINT32_MAX));
    assert(cfw_display_lease_live(89999u, 89998u));
    assert(!cfw_display_lease_live(89999u, 89999u));
    assert(!cfw_display_lease_live(89999u, 90000u));

    fresh(1);
    g_now = 172800000u;
    control(1, 2);
    assert(g_ctx.lens.dark && g_state == 0);
    g_now = 120000u;
    tick();
    assert(!g_ctx.lens.dark && g_state == 1);
}

static void test_lease_lapse_lights_the_lens(void) {
    fresh(1);
    control(1, 2);
    for (int i = 0; i < 60; i++) {
        g_now += 1000;
        tick();
    }
    control(1, 2);
    assert(g_ctx.lens.dark && g_ctx.lens.lease_deadline == g_now + 90000);
    for (int i = 0; i < 89; i++) {
        g_now += 1000;
        tick();
    }
    assert(g_ctx.lens.dark);
    g_now += 1000;
    tick();
    assert(!g_ctx.lens.dark && !g_ctx.lens.ticking && g_ctx.lens.mask == 0);
    assert(g_ons == 1 && g_state == 1 && g_ctx.lens.ups == 1 && !g_ctx.lens.powered_down);
    assert(g_ctx.lens.full && !g_ctx.lens.blank);

    uint16_t top = 100, bot = 140;
    cfw_lens_rows(&g_ctx, &top, &bot);
    assert(top == 0 && bot == PANEL_H && !g_ctx.lens.full);
    top = 100; bot = 140;
    cfw_lens_rows(&g_ctx, &top, &bot);
    assert(top == 100 && bot == 140);
}

static void test_clear_mask_lights_and_respects_stock_sleep(void) {
    fresh(1);
    control(1, 2);
    control(1, 0);
    assert(!g_ctx.lens.dark && g_ons == 1 && g_ctx.lens.lease_deadline == 0);
    assert((status()[0] & 0x0f) == 0 && status()[3] == 1);

    fresh(1);
    g_state = 0;
    control(1, 2);
    assert(g_ctx.lens.dark && g_offs == 0 && !g_ctx.lens.powered_down);
    control(1, 0);
    assert(!g_ctx.lens.dark && g_ons == 0 && g_state == 0);

    fresh(1);
    control(1, 2);
    g_state = 1;
    control(1, 0);
    assert(g_ons == 0);
}

static void test_each_lens_reads_its_own_bit(void) {
    fresh(2);
    control(1, 2);
    assert(!g_ctx.lens.dark && g_offs == 0 && g_ctx.lens.mask == 2);
    assert(status()[0] == 0 && status()[1] == 2);
    control(1, 1);
    assert(g_ctx.lens.dark && g_offs == 1);

    fresh(1);
    control(1, 1);
    assert(!g_ctx.lens.dark && g_offs == 0);
}

static void test_bad_controls(void) {
    fresh(1);
    control(1, 3);
    assert(!g_ctx.lens.dark && g_ctx.lens.mask == 0 && g_sends == 1);
    control(1, -1);
    assert(!g_ctx.lens.dark && g_sends == 2);
    control(9, 2);
    assert(!g_ctx.lens.dark && g_sends == 2);
    uint8_t wrong[5] = {'L', 'P', 2, 1, 2};
    lens_panel_apply_control(wrong, sizeof wrong);
    uint8_t shortm[3] = {'L', 'P', 1};
    lens_panel_apply_control(shortm, sizeof shortm);
    assert(!g_ctx.lens.dark && g_sends == 2);
    control(2, -1);
    assert(g_sends == 3 && status()[0] == 0);
    control(1, 6);
    assert(g_ctx.lens.dark && g_ctx.lens.mask == 2);
}

static void test_dark_copy_without_a_framebuffer(void) {
    fresh(1);
    control(1, 2);
    g_fb_ptr = 0;
    queue_frame();
    cfw_lens_dark_copy(&g_ctx);
    assert(!g_ctx.direct_pending && g_ctx.direct_active == 0 && !g_ctx.lens.blank && g_flushes == 0);
    g_fb_ptr = g_fb;
    cfw_lens_dark_copy(&g_ctx);
    assert(g_ctx.lens.blank && fb_is(0));
}

int main(void) {
    test_right_lens_goes_dark_and_powers_down();
    test_stock_power_up_is_taken_back();
    test_display_lease_after_tick_reset_and_wrap();
    test_lease_lapse_lights_the_lens();
    test_clear_mask_lights_and_respects_stock_sleep();
    test_each_lens_reads_its_own_bit();
    test_bad_controls();
    test_dark_copy_without_a_framebuffer();
    printf("PASS: lens panel control, dark copy, stock power-down and power-up, lease lapse\n");
    return 0;
}

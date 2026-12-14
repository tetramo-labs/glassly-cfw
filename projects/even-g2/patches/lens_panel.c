#include <stdint.h>
#include "cfw_context.h"
#include "lens_panel.h"

typedef int (*lens_panel_fn)(void);
typedef int (*lens_send_fn)(int type, int sid, unsigned char *buf, unsigned len);

#ifndef LENS_HOST_TEST
#define LENS_FW_PANEL_ON    ((lens_panel_fn)0x0047acf1U)
#define LENS_FW_PANEL_OFF   ((lens_panel_fn)0x0047af21U)
#define LENS_FW_PANEL_STATE ((lens_panel_fn)0x0047aef5U)
#define LENS_FW_SEND        ((lens_send_fn)0x0047ef05U)
#endif

#define LENS_CONTROL_VERSION 1u
#define LENS_OP_SET          1u
#define LENS_OP_QUERY        2u
#define LENS_LEASE_MS        90000u
#define LENS_CHECK_MS        1000u
#define LENS_REASSERT_MS     2000u
#define LENS_STATUS_LEN      9u
#define LENS_COLD            __attribute__((noinline, minsize))

void lens_tick(void *arg);

static uint8_t lens_bit(void) {
    return FW_SIDE() == 2u ? (uint8_t)CFW_MESSAGE_LEFT : (uint8_t)CFW_MESSAGE_RIGHT;
}

static int lens_lease_live(const cfw_lens_panel *lp) {
    uint32_t deadline = lp->lease_deadline;
    return deadline != 0u && (int32_t)(deadline - FW_MS_TICK) > 0;
}

LENS_COLD static void lens_arm(customCfwContext *ctx) {
    cfw_lens_panel *lp = &ctx->lens;
    if (lp->ticking) return;
    if (lp->timer == 0u) lp->timer = FW_TIMER_NEW(CFW_FN_ADDR(lens_tick), 0, ctx, 0);
    if (lp->timer == 0u) return;
    lp->ticking = 1u;
    FW_TIMER_START(lp->timer, LENS_CHECK_MS);
}

LENS_COLD static void lens_power_down(cfw_lens_panel *lp) {
    if (LENS_FW_PANEL_STATE() != 1) return;
    if (LENS_FW_PANEL_OFF() == 0) {
        lp->powered_down = 1u;
        lp->downs++;
    }
    lp->down_tick = FW_MS_TICK;
}

LENS_COLD static void lens_light(customCfwContext *ctx) {
    cfw_lens_panel *lp = &ctx->lens;
    lp->lease_deadline = 0u;
    if (!lp->dark) return;
    lp->dark = 0u;
    lp->blank = 0u;
    lp->full = 1u;
    if (lp->powered_down && LENS_FW_PANEL_STATE() == 0) {
        LENS_FW_PANEL_ON();
        lp->ups++;
    }
    lp->powered_down = 0u;
}

LENS_COLD static void lens_darken(customCfwContext *ctx) {
    cfw_lens_panel *lp = &ctx->lens;
    lp->lease_deadline = FW_MS_TICK + LENS_LEASE_MS;
    if (!lp->dark) {
        lp->blank = 0u;
        lp->full = 0u;
        lp->dark = 1u;
        lens_power_down(lp);
    }
    lens_arm(ctx);
}

__attribute__((minsize)) void lens_tick(void *arg) {
    customCfwContext *ctx = (customCfwContext *)arg;
    if (ctx == 0 || ctx->magic != CFW_CTX_MAGIC) return;
    cfw_lens_panel *lp = &ctx->lens;
    lp->ticking = 0u;
    if (!lp->dark) return;
    if (!lens_lease_live(lp)) {
        lp->mask = 0u;
        lens_light(ctx);
        return;
    }
    if ((uint32_t)(FW_MS_TICK - lp->down_tick) >= LENS_REASSERT_MS) lens_power_down(lp);
    lens_arm(ctx);
}

LENS_COLD static void cfw_lens_dark_copy(customCfwContext *ctx) {
    cfw_lens_panel *lp = &ctx->lens;
    uint8_t *fb = FW_DISPLAY_FB;
    const uint8_t *shadow = ctx->direct_shadow;
    if (ctx->direct_pending && shadow != 0) {
        cfw_scene_render_if_due(ctx, (uint8_t *)shadow);
        cfw_stab_copied(ctx, shadow);
        ctx->direct_pending = 0;
        ctx->direct_shadow = 0;
        ctx->gate_held = 0;
        ctx->direct_dirty_bot = 0u;
        if (fb != 0) ctx->direct_active = 1;
    } else if (ctx->cache_lost && !ctx->cache_preparing) {
        cfw_cache_reap(ctx);
    }
    if (fb == 0 || lp->blank) return;
    uint32_t *words = (uint32_t *)(void *)fb;
    #pragma clang loop unroll(disable)
    for (uint32_t i = 0; i < PANEL_BYTES / 4u; i++) words[i] = 0u;
    uint32_t desc[2] = {(uint32_t)(uintptr_t)fb, PANEL_BYTES};
    FW_FLUSH(desc);
    lp->blank = 1u;
}

static void cfw_lens_rows(customCfwContext *ctx, uint16_t *top, uint16_t *bot) {
    if (!ctx->lens.full) return;
    ctx->lens.full = 0u;
    *top = 0u;
    *bot = (uint16_t)PANEL_H;
}

LENS_COLD static void lens_push_status(customCfwContext *ctx) {
    cfw_lens_panel *lp = &ctx->lens;
    uint8_t *p = lp->notify_buf;
    uint8_t *b = p + 7;
    p[0] = 0x08; p[1] = 0x03;
    p[2] = 0x10; p[3] = 0x00;
    p[4] = 0xca; p[5] = 0x08;
    p[6] = (uint8_t)LENS_STATUS_LEN;
    b[0] = 'L'; b[1] = 'P'; b[2] = (uint8_t)LENS_CONTROL_VERSION;
    b[3] = (uint8_t)((lp->dark ? 0x01u : 0u) | (lens_lease_live(lp) ? 0x02u : 0u) |
                     (lp->powered_down ? 0x04u : 0u) | (lp->blank ? 0x08u : 0u) |
                     (lp->ticking ? 0x10u : 0u));
    b[4] = (uint8_t)FW_SIDE();
    b[5] = lp->mask;
    b[6] = (uint8_t)LENS_FW_PANEL_STATE();
    b[7] = lp->downs;
    b[8] = lp->ups;
    LENS_FW_SEND(1, 9, p, 7u + LENS_STATUS_LEN);
}

__attribute__((minsize)) void lens_panel_apply_control(const uint8_t *data, uint32_t len) {
    if (len < 4u || data[0] != 'L' || data[1] != 'P' || data[2] != LENS_CONTROL_VERSION) return;
    customCfwContext *ctx = getCustomCfwContext();
    if (ctx == 0) return;
    if (data[3] == LENS_OP_SET) {
        if (len >= 5u && (data[4] & 3u) != 3u) {
            ctx->lens.mask = (uint8_t)(data[4] & 3u);
            if (ctx->lens.mask & lens_bit()) lens_darken(ctx);
            else lens_light(ctx);
        }
    } else if (data[3] != LENS_OP_QUERY) {
        return;
    }
    lens_push_status(ctx);
}

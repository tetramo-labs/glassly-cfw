#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfw_context.h"
#undef FW_MS_TICK
static uint32_t g_now;
#define FW_MS_TICK g_now
#include "debug.h"
#include "message_transport.h"

#define PANEL_W 640u
#define PANEL_H 480u
#define PANEL_STRIDE (PANEL_W / 2u)
#define PANEL_BYTES (PANEL_STRIDE * PANEL_H)

static customCfwContext g_ctx;
static customCfwContext *peekCustomCfwContext(void) { return &g_ctx; }
static customCfwContext *getCustomCfwContext(void) { return &g_ctx; }

static uint32_t g_side = 1;
static uint32_t stub_side(void) { return g_side; }
#define FW_SIDE stub_side

static uint8_t g_table[5 * 16];
static uint32_t g_compass_open;
static uint8_t g_imu_mode;
static int g_compass_starts, g_compass_stops, g_mode_sets, g_fixed_calls;
static uint32_t g_applied_batch;
static uint8_t g_applied_flags;
static uint16_t g_batch_now;
static uint8_t g_gyro_now;
static int g_mode_set_ignored;

static uint32_t table_batch(unsigned mode) {
    uint32_t v;
    memcpy(&v, g_table + mode * 16 + 12, 4);
    return v;
}
static void table_row(unsigned mode, uint8_t flags, uint32_t period, uint32_t batch) {
    memset(g_table + mode * 16, 0, 16);
    g_table[mode * 16] = flags;
    memcpy(g_table + mode * 16 + 4, &period, 4);
    memcpy(g_table + mode * 16 + 12, &batch, 4);
}
static int stub_set_mode(uint32_t mode) {
    g_mode_sets++;
    if (g_mode_set_ignored) return 0;
    g_imu_mode = (uint8_t)mode;
    g_applied_batch = table_batch(mode);
    g_applied_flags = g_table[mode * 16];
    g_batch_now = (uint16_t)g_applied_batch;
    g_gyro_now = (g_applied_flags & 2) != 0;
    return 0;
}
static int stub_compass_start(void) {
    g_compass_starts++;
    if (!g_compass_open) { g_compass_open = 1; stub_set_mode(2); g_mode_sets--; }
    return 0;
}
static int stub_compass_stop(void) {
    g_compass_stops++;
    g_compass_open = 0;
    g_imu_mode = 0;
    return 0;
}
static void stub_fixed(const int32_t *fixed, void *out, uint32_t shift, uint32_t count) {
    (void)fixed; (void)out; (void)shift; (void)count;
    g_fixed_calls++;
}
static uint8_t g_sent[80];
static unsigned g_sent_len, g_sends;
static int stub_send(int type, int sid, unsigned char *buf, unsigned len) {
    assert(type == 1 && sid == 9 && len <= sizeof(g_sent));
    memcpy(g_sent, buf, len);
    g_sent_len = len;
    g_sends++;
    return 0;
}
#define STAB_HOST_TEST
#define STAB_FW_FIXED_TO_FLOAT stub_fixed
#define STAB_FW_HUB_SET_MODE   stub_set_mode
#define STAB_FW_SEND           stub_send
#define STAB_FW_COMPASS_OPEN   g_compass_open
#define STAB_FW_IMU_MODE       g_imu_mode
#define STAB_FW_MODE_TABLE     ((volatile uint8_t *)g_table)
#define STAB_FW_BATCH_NOW      g_batch_now
#define STAB_FW_GYRO_NOW       g_gyro_now
static uint32_t g_wear;
static uint32_t stub_wear(void) { return g_wear; }
#define STAB_FW_WEAR_STATUS    stub_wear
#define FW_COMPASS_START stub_compass_start
#define FW_COMPASS_STOP  stub_compass_stop

static int g_timer_starts, g_timer_stops, g_timer_deletes;
static uint32_t g_timer_ms;
static uint32_t stub_timer_new(void *cb, uint32_t type, void *arg, void *attr) {
    (void)cb; (void)type; (void)arg; (void)attr;
    return 0x51ab;
}
static int stub_timer_start(uint32_t handle, uint32_t ms) { (void)handle; g_timer_starts++; g_timer_ms = ms; return 0; }
static int stub_timer_stop(uint32_t handle) { (void)handle; g_timer_stops++; return 0; }
static int stub_timer_delete(uint32_t handle) { (void)handle; g_timer_deletes++; return 0; }
#define FW_TIMER_NEW stub_timer_new
#define FW_TIMER_START stub_timer_start
#define FW_TIMER_STOP stub_timer_stop
#define FW_TIMER_DELETE stub_timer_delete

static int g_gate_busy, g_gate_held, g_sem;
static int stub_sem_take(void *sem, uint32_t ticks) {
    (void)sem; (void)ticks;
    if (g_gate_busy || g_gate_held) return 0;
    g_gate_held = 1;
    return 1;
}
static void stub_gate_signal(void) { assert(g_gate_held); g_gate_held = 0; }
static void *g_sem_handle = &g_sem;
#define FW_SEM_TAKE stub_sem_take
#define FW_DISPLAY_SIGNAL stub_gate_signal
#define FW_DISPLAY_SEM g_sem_handle

static uint8_t g_bridge[8];
static int g_bridge_sends, g_bridge_fail;
static int stub_bridge_send(uint16_t sid, const uint8_t *envelope, uint16_t length, void *arg) {
    assert(sid == CFW_MESSAGE_SID && length == 6 && arg == 0);
    if (g_bridge_fail) return -1;
    memcpy(g_bridge, envelope, 6);
    g_bridge_sends++;
    return 0;
}
#define CFW_BRIDGE_SEND stub_bridge_send

static uint8_t g_shadow[PANEL_BYTES], g_fb[PANEL_BYTES], g_want[PANEL_BYTES];
static uint32_t g_copied_rows, g_jobs;

static void cfw_stab_job(customCfwContext *ctx, uint16_t *top, uint16_t *bot);
static void cfw_present_rows(customCfwContext *ctx, const uint8_t *buf, uint16_t ftop, uint16_t fbot,
                             cfw_rectlist *rl) {
    cfw_stab_job(ctx, &ftop, &fbot);
    if (ctx->direct_pending && ctx->direct_dirty_bot != 0u) {
        if (ctx->direct_dirty_top < ftop) ftop = ctx->direct_dirty_top;
        if (ctx->direct_dirty_bot > fbot) fbot = ctx->direct_dirty_bot;
    }
    if (fbot <= ftop) { ftop = 0u; fbot = (uint16_t)PANEL_H; }
    ctx->direct_dirty_top = ftop;
    ctx->direct_dirty_bot = fbot;
    ctx->direct_shadow = buf;
    ctx->direct_pending = 1;
    if (rl) rl->direct_submitted = 1;
}

#include "../stabilize.c"

static void display_task(void) {
    customCfwContext *ctx = &g_ctx;
    if (!ctx->direct_pending) return;
    uint32_t top = ctx->direct_dirty_top, bot = ctx->direct_dirty_bot;
    assert(top < bot && bot <= PANEL_H);
    if (cfw_stab_shifted(ctx)) cfw_stab_copy_rows(ctx, g_fb, ctx->direct_shadow, top, bot);
    else memcpy(g_fb + top * PANEL_STRIDE, ctx->direct_shadow + top * PANEL_STRIDE, (bot - top) * PANEL_STRIDE);
    cfw_stab_copied(ctx, ctx->direct_shadow);
    g_copied_rows += bot - top;
    g_jobs++;
    ctx->direct_pending = 0;
    ctx->direct_shadow = 0;
    ctx->direct_dirty_bot = 0;
    ctx->direct_active = 1;
    if (g_gate_held) g_gate_held = 0;
}

static unsigned pixel(const uint8_t *buf, int x, int y) {
    if (x < 0 || y < 0 || x >= (int)PANEL_W || y >= (int)PANEL_H) return 0;
    uint8_t b = buf[(unsigned)y * PANEL_STRIDE + (unsigned)x / 2u];
    return (x & 1) ? (b & 15u) : (b >> 4);
}
static void put_pixel(uint8_t *buf, int x, int y, unsigned c) {
    uint8_t *p = buf + (unsigned)y * PANEL_STRIDE + (unsigned)x / 2u;
    if (x & 1) *p = (uint8_t)((*p & 0xf0u) | c);
    else *p = (uint8_t)((*p & 0x0fu) | (c << 4));
}
static void expect_glass(const char *what) {
    int dx = g_ctx.stab.fb_dx, dy = g_ctx.stab.fb_dy;
    for (int y = 0; y < (int)PANEL_H; y++)
        for (int x = 0; x < (int)PANEL_W; x++)
            put_pixel(g_want, x, y, pixel(g_shadow, x - dx, y - dy));
    if (memcmp(g_want, g_fb, PANEL_BYTES) != 0) {
        for (unsigned i = 0; i < PANEL_BYTES; i++)
            if (g_want[i] != g_fb[i]) {
                fprintf(stderr, "%s: glass differs at row %u byte %u (offset %d,%d)\n", what,
                        i / PANEL_STRIDE, i % PANEL_STRIDE, dx, dy);
                break;
            }
        abort();
    }
}

static void draw_box(int x, int y, int w, int h, unsigned c) {
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++) put_pixel(g_shadow, xx, yy, c);
}
static void present_rows(unsigned top, unsigned bot) {
    cfw_rectlist rl;
    memset(&rl, 0, sizeof rl);
    assert(stub_sem_take(g_sem_handle, 0));
    cfw_present_rows(&g_ctx, g_shadow, (uint16_t)top, (uint16_t)bot, &rl);
    display_task();
}

static void fresh(void) {
    memset(&g_ctx, 0, sizeof g_ctx);
    g_ctx.magic = CFW_CTX_MAGIC;
    memset(g_shadow, 0, sizeof g_shadow);
    memset(g_fb, 0, sizeof g_fb);
    g_ctx.framebuffer_shadow = g_shadow;
    g_now = 100000;
    g_ctx.direct_lease_deadline = g_now + 90000;
    g_side = 1;
    g_gate_busy = g_gate_held = 0;
    g_compass_open = 0;
    g_imu_mode = 0;
    g_batch_now = 10;
    g_gyro_now = 0;
    g_mode_set_ignored = 0;
    g_wear = 2;
    g_compass_starts = g_compass_stops = g_mode_sets = 0;
    g_bridge_sends = g_bridge_fail = 0;
    g_timer_starts = g_timer_stops = g_timer_deletes = 0;
    g_sends = 0;
    g_copied_rows = g_jobs = 0;
    table_row(0, 0x01, 10000, 10);
    table_row(1, 0x01, 10000, 10);
    table_row(2, 0x03, 10000, 10);
    table_row(3, 0, 0, 0);
    table_row(4, 0x01, 10000, 10);
}

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static unsigned control(uint8_t *m, unsigned flags, unsigned axis_h, unsigned axis_v, unsigned max_h,
                        unsigned max_v, unsigned lead, unsigned period, unsigned batch,
                        unsigned gain_h, unsigned gain_v, unsigned recenter_cs) {
    m[0] = 'G'; m[1] = 'S'; m[2] = 1; m[3] = 1;
    m[4] = (uint8_t)flags; m[5] = (uint8_t)axis_h; m[6] = (uint8_t)axis_v; m[7] = (uint8_t)max_h;
    m[8] = (uint8_t)max_v; m[9] = (uint8_t)lead; m[10] = (uint8_t)period; m[11] = (uint8_t)batch;
    put16(m + 12, gain_h); put16(m + 14, gain_v); put16(m + 16, recenter_cs);
    m[18] = 0; m[19] = 0;
    return 20;
}
static void configure(unsigned flags, unsigned gain, unsigned recenter_cs, unsigned batch) {
    uint8_t m[20];
    unsigned n = control(m, flags, 0, 2, 64, 96, 0, 20, batch, gain, gain, recenter_cs);
    stabilizer_apply_control(m, n);
}

static void feed(int32_t x_dps_q16, int32_t y_dps_q16, int32_t z_dps_q16, unsigned samples, unsigned step_ms) {
    int32_t fixed[3] = {x_dps_q16, y_dps_q16, z_dps_q16};
    float out[3];
    for (unsigned i = 0; i < samples; i++) {
        g_now += step_ms;
        stab_gyro_capture(fixed, out, 16, 3);
    }
}
static void feed_state(stab_state *s, uint32_t *now, int32_t x, int32_t y, int32_t z, unsigned samples) {
    int32_t rate[3] = {x, y, z};
    for (unsigned i = 0; i < samples; i++) {
        *now += 10;
        stab_sample(s, rate, *now);
    }
}
#define DPS(v) ((int32_t)((v) * 65536))

static void core_state(stab_state *s, unsigned gain, unsigned recenter_cs, unsigned axis_h, unsigned lead) {
    uint8_t raw[16] = {0};
    stab_config c;
    raw[0] = STAB_FLAG_ENABLED; raw[1] = (uint8_t)axis_h; raw[2] = 2; raw[3] = 64; raw[4] = 96;
    raw[5] = (uint8_t)lead; raw[6] = 20; raw[7] = 2;
    put16(raw + 8, gain); put16(raw + 10, gain); put16(raw + 12, recenter_cs);
    memset(s, 0, sizeof *s);
    assert(stab_parse_config(&c, raw, sizeof raw));
    stab_configure(s, &c);
}

static void test_core_integrates_degrees_to_pixels(void) {
    stab_state s;
    uint32_t now = 5000;
    int16_t dx, dy;
    core_state(&s, 28 * 16, 0, 0, 0);
    feed_state(&s, &now, DPS(20), 0, 0, 10);
    stab_output(&s, &dx, &dy);
    assert(dx == 56 && dy == 0);
    assert(s.pos[0] > (55 << 16) + 32768 && s.pos[0] < (56 << 16) + 32768);

    core_state(&s, 28 * 16, 0, STAB_AXIS_INVERT, 0);
    feed_state(&s, &now, DPS(20), 0, 0, 10);
    stab_output(&s, &dx, &dy);
    assert(dx == -56 && dy == 0);

    core_state(&s, 28 * 16, 0, 0, 0);
    feed_state(&s, &now, 0, 0, DPS(-10), 10);
    stab_output(&s, &dx, &dy);
    assert(dx == 0 && dy == -28);
}

static void test_core_travel_limit_and_recenter(void) {
    stab_state s;
    uint32_t now = 5000;
    int16_t dx, dy;
    core_state(&s, 28 * 16, 0, 0, 0);
    feed_state(&s, &now, DPS(100), 0, DPS(100), 100);
    stab_output(&s, &dx, &dy);
    assert(dx == 64 && dy == 96);
    feed_state(&s, &now, DPS(-20), 0, 0, 10);
    stab_output(&s, &dx, &dy);
    assert(dx == 8);

    core_state(&s, 28 * 16, 30, 0, 0);
    feed_state(&s, &now, DPS(20), 0, 0, 10);
    int32_t peak = s.pos[0];
    assert(peak > (44 << 16) && peak < (56 << 16));
    feed_state(&s, &now, 0, 0, 0, 30);
    assert(s.pos[0] > peak * 34 / 100 && s.pos[0] < peak * 39 / 100);
    feed_state(&s, &now, 0, 0, 0, 300);
    stab_output(&s, &dx, &dy);
    assert(dx == 0 && dy == 0);
}

static void test_core_learns_gyro_bias(void) {
    stab_state s;
    uint32_t now = 5000;
    int16_t dx, dy;
    core_state(&s, 28 * 16, 0, 0, 0);
    stab_begin(&s);
    feed_state(&s, &now, DPS(1), DPS(-2), DPS(0.5), STAB_WARMUP_SAMPLES);
    assert(s.pos[0] == 0 && s.pos[1] == 0);
    assert(s.bias[0] > DPS(0.99) && s.bias[0] <= DPS(1));
    assert(s.bias[1] < DPS(-1.99) && s.bias[1] >= DPS(-2));
    feed_state(&s, &now, DPS(1), DPS(-2), DPS(0.5), 2000);
    stab_output(&s, &dx, &dy);
    assert(dx == 0 && dy == 0);
    feed_state(&s, &now, DPS(21), DPS(-2), DPS(0.5), 10);
    stab_output(&s, &dx, &dy);
    assert(dx == 56 && dy == 0);
    assert(s.peak[0] > DPS(19.9) && s.peak[0] < DPS(20.1));
}

static void test_core_measures_the_sample_period(void) {
    stab_state s;
    uint32_t now = 5000;
    int32_t rate[3] = {DPS(20), 0, 0};
    int16_t dx, dy;
    core_state(&s, 28 * 16, 0, 0, 0);
    for (unsigned i = 0; i < 202; i++) { now += 20; stab_sample(&s, (int32_t[3]){0, 0, 0}, now); }
    assert(s.sample_us == 20000);
    for (unsigned i = 0; i < 5; i++) { now += 20; stab_sample(&s, rate, now); }
    stab_output(&s, &dx, &dy);
    assert(dx == 56);

    core_state(&s, 28 * 16, 0, 0, 0);
    for (unsigned i = 0; i < 50; i++) { now += 10; stab_sample(&s, (int32_t[3]){0, 0, 0}, now); }
    now += 400;
    for (unsigned i = 0; i < 300; i++) { now += 10; stab_sample(&s, (int32_t[3]){0, 0, 0}, now); }
    assert(s.sample_us == 10000);
}

static void test_direction_switched_off_returns_to_the_middle(void) {
    stab_state s;
    uint32_t now = 5000;
    int16_t dx, dy;
    uint8_t raw[16] = {STAB_FLAG_ENABLED, 0, 2, 64, 0xe0, 0, 20, 2, 0xc0, 0x01, 0xc0, 0x01, 0, 0, 0, 1};
    stab_config c;
    core_state(&s, 28 * 16, 0, 0, 0);
    feed_state(&s, &now, DPS(20), 0, DPS(20), 10);
    stab_output(&s, &dx, &dy);
    assert(dx == 56 && dy == 56);
    raw[8] = raw[9] = 0;
    assert(stab_parse_config(&c, raw, sizeof raw));
    stab_configure(&s, &c);
    stab_output(&s, &dx, &dy);
    assert(dx == 0 && dy == 56 && s.cfg.max_v == 480);
    feed_state(&s, &now, DPS(20), 0, DPS(100), 100);
    stab_output(&s, &dx, &dy);
    assert(dx == 0 && dy == 480);
}

static void test_core_output_hysteresis_and_lead(void) {
    stab_state s;
    int16_t dx, dy;
    core_state(&s, 28 * 16, 0, 0, 0);
    s.pos[1] = 5 << 16;
    stab_output(&s, &dx, &dy);
    assert(dy == 5);
    for (int i = 0; i < 20; i++) {
        s.pos[1] = (5 << 16) + ((i & 1) ? 45000 : -45000);
        assert(stab_output(&s, &dx, &dy) == 0 && dy == 5);
    }
    s.pos[1] = (5 << 16) + 52000;
    assert(stab_output(&s, &dx, &dy) == 1 && dy == 6);
    s.pos[0] = -7 * 65536 - 100;
    stab_output(&s, &dx, &dy);
    assert(dx == -8);
    s.pos[0] = -3 * 65536;
    stab_output(&s, &dx, &dy);
    assert(dx == -4 || dx == -2);
    assert((dx & 1) == 0);

    core_state(&s, 28 * 16, 0, 0, 20);
    s.pos[1] = 10 << 16;
    s.vel[1] = 1 << 16;
    stab_output(&s, &dx, &dy);
    assert(dy == 12);
}

static void test_config_is_clamped(void) {
    uint8_t raw[16] = {0xff, 0x82, 0x01, 200, 200, 250, 5, 99, 0xff, 0xff, 0xff, 0xff, 0x34, 0x12, 0, 0};
    stab_config c;
    assert(stab_parse_config(&c, raw, sizeof raw));
    assert(c.flags == (STAB_FLAG_ENABLED | STAB_FLAG_STOCK_BATCH));
    assert(c.axis_h == 0x82 && c.axis_v == 0x01);
    assert(c.max_h == 200 && c.max_v == 200 && c.lead_ms == 100);
    raw[14] = 1; raw[15] = 1;
    assert(stab_parse_config(&c, raw, sizeof raw));
    assert(c.max_h == 320 && c.max_v == 456);
    raw[3] = 0x2d; raw[4] = 0x2c; raw[15] = 2;
    assert(stab_parse_config(&c, raw, sizeof raw));
    assert(c.max_h == 300 && c.max_v == 480);
    {
        uint8_t echo[16];
        stab_write_config(&c, echo);
        assert(echo[3] == 0x2c && echo[14] == 1 && echo[4] == 0xe0 && echo[15] == 1);
    }
    raw[14] = raw[15] = 0;
    assert(c.period_ms == 10 && c.batch == 10);
    assert(c.gain_h == STAB_GAIN_MAX && c.gain_v == STAB_GAIN_MAX && c.recenter_cs == 0x1234);
    raw[6] = 0; raw[7] = 0;
    assert(stab_parse_config(&c, raw, sizeof raw));
    assert(c.period_ms == 20 && c.batch == 2);
    raw[8] = raw[9] = raw[10] = raw[11] = 0;
    assert(stab_parse_config(&c, raw, sizeof raw));
    assert(c.flags == STAB_FLAG_STOCK_BATCH);
    raw[1] = 3;
    assert(!stab_parse_config(&c, raw, sizeof raw));
    assert(!stab_parse_config(&c, raw, 15));
}

static void test_phone_default_configuration_is_understood(void) {
    static const uint8_t phone[] = {0x47, 0x53, 1, 1, 1, 1, 0x82, 24, 24, 40, 20, 1,
                                    0xC0, 0x01, 0xC0, 0x01, 30, 0, 0, 0};
    fresh();
    stabilizer_apply_control(phone, sizeof phone);
    const stab_config *c = &g_ctx.stab.core.cfg;
    assert(c->flags == STAB_FLAG_ENABLED && c->axis_h == 1 && c->axis_v == (2 | STAB_AXIS_INVERT));
    assert(c->max_h == 24 && c->max_v == 24 && c->lead_ms == 40 && c->period_ms == 20 && c->batch == 1);
    assert(c->gain_h == 448 && c->gain_v == 448 && c->recenter_cs == 30);
    assert(g_sends == 1 && memcmp(g_sent + 7 + 8, phone + 4, 16) == 0);
}

static void test_shifted_copy_matches_reference(void) {
    static const int offsets[][2] = {{0, 0}, {2, 0}, {-2, 0}, {6, 3}, {-10, -7}, {8, 0}, {-8, 5},
                                     {64, 96}, {-64, -96}, {30, -1}, {-34, 1}, {320, 480}, {-320, -480},
                                     {318, -479}, {-250, 300}, {0, 479}, {638, 0}};
    fresh();
    srand(7);
    for (unsigned i = 0; i < PANEL_BYTES; i++) g_shadow[i] = (uint8_t)rand();
    for (unsigned k = 0; k < sizeof offsets / sizeof offsets[0]; k++) {
        memset(g_fb, 0xee, sizeof g_fb);
        g_ctx.stab.job_dx = (int16_t)offsets[k][0];
        g_ctx.stab.job_dy = (int16_t)offsets[k][1];
        cfw_stab_copy_rows(&g_ctx, g_fb, g_shadow, 0, PANEL_H);
        g_ctx.stab.fb_dx = g_ctx.stab.job_dx;
        g_ctx.stab.fb_dy = g_ctx.stab.job_dy;
        expect_glass("shifted copy");
    }
}

static void test_glass_follows_offsets_and_content(void) {
    fresh();
    configure(STAB_FLAG_ENABLED, 28 * 16, 0, 2);
    cfw_stabilizer *st = &g_ctx.stab;
    draw_box(100, 150, 300, 120, 9);
    present_rows(0, PANEL_H);
    expect_glass("first frame");
    assert(st->ext_top == 150 && st->ext_bot == 270);

    g_side = 2;
    uint32_t before = g_copied_rows;
    st->want_dx = 6; st->want_dy = -4;
    stab_apply(&g_ctx);
    display_task();
    expect_glass("offset only");
    assert(st->fb_dx == 6 && st->fb_dy == -4);
    assert(g_copied_rows - before == 124);

    draw_box(40, 300, 80, 10, 5);
    present_rows(300, 310);
    expect_glass("content under an offset");
    assert(st->ext_top == 150 && st->ext_bot == 310);

    before = g_copied_rows;
    st->want_dx = -12; st->want_dy = 9;
    draw_box(500, 20, 60, 6, 3);
    present_rows(20, 26);
    expect_glass("content and offset together");
    assert(st->ext_top == 20 && st->ext_bot == 310);

    srand(11);
    for (int i = 0; i < 300; i++) {
        int kind = rand() % 4;
        if (kind != 0) {
            int wide = (rand() % 4) == 0;
            st->want_dx = (int16_t)(((rand() % (wide ? 321 : 65)) - (wide ? 160 : 32)) * 2);
            st->want_dy = (int16_t)((rand() % (wide ? 961 : 193)) - (wide ? 480 : 96));
        }
        if (kind == 1) {
            stab_apply(&g_ctx);
            display_task();
        } else if (kind == 3 && (rand() % 6) == 0) {
            memset(g_shadow, 0, sizeof g_shadow);
            draw_box(rand() % 500, 100 + rand() % 200, 100, 30, 12);
            present_rows(0, PANEL_H);
        } else {
            int y = rand() % 460, h = 1 + rand() % 20, x = rand() % 600;
            draw_box(x, y, 1 + rand() % 40, h, (unsigned)(rand() % 16));
            present_rows((unsigned)y, (unsigned)(y + h));
        }
        expect_glass("random traffic");
        assert(!g_gate_held);
    }

    memset(g_shadow, 0, sizeof g_shadow);
    present_rows(0, PANEL_H);
    expect_glass("blank frame");
    assert(st->ext_top >= st->ext_bot);
    uint32_t jobs = g_jobs;
    st->want_dx = 20; st->want_dy = 20;
    stab_apply(&g_ctx);
    assert(g_jobs == jobs && !g_ctx.direct_pending && !g_gate_held);
    assert(st->fb_dx == 20 && st->fb_dy == 20);
}

static void test_busy_gate_skips_and_coalesced_presents_union(void) {
    fresh();
    configure(STAB_FLAG_ENABLED, 28 * 16, 0, 2);
    cfw_stabilizer *st = &g_ctx.stab;
    g_side = 2;
    draw_box(10, 200, 100, 50, 7);
    present_rows(0, PANEL_H);
    st->want_dy = 5;
    g_gate_busy = 1;
    stab_apply(&g_ctx);
    assert(st->skipped == 1 && !g_ctx.direct_pending);
    g_gate_busy = 0;

    cfw_rectlist rl;
    memset(&rl, 0, sizeof rl);
    assert(stub_sem_take(g_sem_handle, 0));
    draw_box(10, 400, 20, 4, 2);
    cfw_present_rows(&g_ctx, g_shadow, 400, 404, &rl);
    st->want_dy = -3;
    draw_box(10, 20, 20, 4, 2);
    cfw_present_rows(&g_ctx, g_shadow, 20, 24, &rl);
    display_task();
    expect_glass("coalesced presents");
    assert(st->fb_dy == -3);
}

static void test_session_runs_the_imu_and_restores_it(void) {
    fresh();
    cfw_stabilizer *st = &g_ctx.stab;
    draw_box(100, 150, 300, 120, 9);
    present_rows(0, PANEL_H);
    configure(STAB_FLAG_ENABLED, 28 * 16, 0, 2);
    assert(st->ticking && g_timer_ms == 20 && !st->imu_on && g_compass_starts == 0);
    assert(g_sends == 1 && g_sent_len == 68 && g_sent[4] == 0xba && g_sent[5] == 0x08 && g_sent[6] == 61);

    stab_tick(&g_ctx);
    assert(st->imu_on && st->imu_owned && st->sampling && g_compass_starts == 1);
    assert(g_imu_mode == 2 && g_applied_batch == 2 && (g_applied_flags & 2));
    assert(table_batch(1) == 2 && (g_table[16] & 2) && table_batch(0) == 10 && table_batch(4) == 10);
    assert(st->ticking);

    feed(0, 0, 0, STAB_WARMUP_SAMPLES, 10);
    int starts = g_timer_starts;
    feed(DPS(20), 0, DPS(-10), 10, 10);
    assert(g_fixed_calls > 0);
    assert(g_timer_starts == starts + 10 && g_timer_ms == 1);
    feed(0, 0, 0, 2, 0);
    assert(g_timer_starts == starts + 10);
    int sends = g_bridge_sends;
    stab_tick(&g_ctx);
    assert(g_timer_ms == 20);
    assert(st->want_dx == 56 && st->want_dy == -28);
    g_now += 7;
    assert(g_bridge_sends == sends + 1 && g_bridge[0] == 4 && g_bridge[1] == CFW_MESSAGE_RIGHT);
    assert(g_bridge[2] == 56 && g_bridge[3] == 0 && g_bridge[4] == 0xe4 && g_bridge[5] == 0xff);
    display_task();
    expect_glass("driven by the gyro");
    assert(st->fb_dx == 56 && st->fb_dy == -28 && st->presents == 1);

    uint8_t query[4] = {'G', 'S', 1, 2};
    stabilizer_apply_control(query, sizeof query);
    const uint8_t *b = g_sent + 7;
    assert(b[0] == 'G' && b[1] == 'S' && b[2] == 1);
    assert(b[3] == (0x01 | 0x02 | 0x04 | 0x08 | 0x10 | 0x20 | 0x40 | 0x80));
    assert(b[4] == 1 && b[5] == 2 && b[6] == 2 && b[7] == 0 && b[54] == 1 && b[55] == 0x80);
    assert(b[8] == STAB_FLAG_ENABLED && b[11] == 64 && b[12] == 96 && b[14] == 20 && b[15] == 2);
    assert(b[24] == (10000 & 0xff) && b[25] == (10000 >> 8));
    assert(b[26] == STAB_WARMUP_SAMPLES + 12 && b[30] == 1);
    assert(b[56] == 7 && b[57] == 7 && b[58] == 0 && b[59] == 0 && b[60] == 0 && st->latency_max == 0);
    assert(b[38] == 56 && b[39] == 0 && b[40] == 0xe4 && b[41] == 0xff);
    assert(b[42] == (20 * 16) % 256 && b[43] == (20 * 16) / 256);
    assert(b[46] == (uint8_t)(-10 * 16) && b[47] == 0xff);
    assert(st->core.peak[0] == 0);

    g_now += 400;
    for (int i = 0; i < 40; i++) { stab_tick(&g_ctx); display_task(); g_now += 20; }
    assert(st->want_dx == 0 && st->want_dy == 0);
    expect_glass("settled without samples");

    configure(0, 28 * 16, 0, 2);
    stab_tick(&g_ctx);
    assert(!st->imu_on && !st->sampling && g_compass_stops == 1 && g_compass_open == 0);
    assert(table_batch(1) == 10 && table_batch(2) == 10 && g_table[16] == 0x01 && g_table[32] == 0x03);
    assert(g_bridge[2] == 0 && g_bridge[4] == 0);
    assert(!st->ticking);
}

static void test_latency_forgets_an_offset_that_was_taken_back(void) {
    fresh();
    cfw_stabilizer *st = &g_ctx.stab;
    draw_box(100, 150, 300, 120, 9);
    present_rows(0, PANEL_H);
    configure(STAB_FLAG_ENABLED, 28 * 16, 0, 2);
    stab_tick(&g_ctx);
    feed(0, 0, 0, STAB_WARMUP_SAMPLES, 10);
    feed(DPS(20), 0, 0, 10, 10);
    g_gate_busy = 1;
    stab_tick(&g_ctx);
    assert(st->want_dx == 56 && st->fb_dx == 0 && st->offset_timed && st->skipped == 1);
    feed(DPS(-20), 0, 0, 10, 10);
    stab_tick(&g_ctx);
    assert(st->want_dx == 0 && !st->offset_timed && !g_ctx.direct_pending);
    g_gate_busy = 0;
    for (int i = 0; i < 40; i++) feed(0, 0, 0, 1, 10);
    feed(0, 0, DPS(20), 10, 10);
    stab_tick(&g_ctx);
    assert(st->want_dy == 56 && g_ctx.direct_pending);
    g_now += 5;
    display_task();
    expect_glass("offset after one was taken back");
    assert(st->latency_last == 5 && st->latency_max == 5);
}

static void test_compass_is_shared_with_mode_10(void) {
    fresh();
    draw_box(100, 150, 300, 120, 9);
    present_rows(0, PANEL_H);
    cfw_stabilizer *st = &g_ctx.stab;
    stub_compass_start();
    g_compass_starts = 0;
    g_ctx.compass_forward = 1;
    assert(g_applied_batch == 10);
    configure(STAB_FLAG_ENABLED, 28 * 16, 0, 1);
    stab_tick(&g_ctx);
    assert(st->imu_on && !st->imu_owned && g_compass_starts == 0);
    assert(g_mode_sets == 1 && g_applied_batch == 1);

    g_ctx.compass_forward = 0;
    assert(cfw_compass_release(&g_ctx) == 0);
    assert(g_compass_stops == 0 && st->imu_owned && g_compass_open);

    configure(STAB_FLAG_ENABLED, 28 * 16, 0, 4);
    assert(g_mode_sets == 2 && g_applied_batch == 4 && table_batch(2) == 4);
    configure(STAB_FLAG_ENABLED | STAB_FLAG_STOCK_BATCH, 28 * 16, 0, 4);
    assert(g_mode_sets == 3 && g_applied_batch == 10);

    g_ctx.compass_forward = 1;
    configure(0, 28 * 16, 0, 4);
    stab_tick(&g_ctx);
    assert(!st->imu_on && g_compass_stops == 0 && g_compass_open && g_mode_sets == 4 && g_applied_batch == 10);
    assert(cfw_compass_release(&g_ctx) == 0 && g_compass_stops == 1);
}

static void test_compass_closed_elsewhere_is_reopened(void) {
    fresh();
    draw_box(100, 150, 300, 120, 9);
    present_rows(0, PANEL_H);
    cfw_stabilizer *st = &g_ctx.stab;
    configure(STAB_FLAG_ENABLED, 28 * 16, 0, 2);
    stab_tick(&g_ctx);
    assert(g_compass_starts == 1);
    stub_compass_stop();
    g_now += 500;
    stab_tick(&g_ctx);
    assert(g_compass_starts == 1);
    g_now += 600;
    stab_tick(&g_ctx);
    assert(g_compass_starts == 2 && g_compass_open && g_applied_batch == 2 && st->imu_starts == 2);
}

static void test_mode_that_ignores_the_row_is_reapplied_a_few_times(void) {
    fresh();
    draw_box(100, 150, 300, 120, 9);
    present_rows(0, PANEL_H);
    cfw_stabilizer *st = &g_ctx.stab;
    g_compass_open = 1;
    g_imu_mode = 1;
    g_mode_set_ignored = 1;
    configure(STAB_FLAG_ENABLED, 28 * 16, 0, 2);
    stab_tick(&g_ctx);
    assert(st->imu_on && g_compass_starts == 0 && g_mode_sets == 1);
    for (int i = 0; i < 10; i++) { g_now += 1000; stab_tick(&g_ctx); }
    assert(g_mode_sets == 1 + 3 && st->reapplies == 3);
    g_mode_set_ignored = 0;
    stub_set_mode(1);
    g_mode_sets = 0;
    for (int i = 0; i < 3; i++) { g_now += 1000; stab_tick(&g_ctx); }
    assert(g_mode_sets == 0 && g_batch_now == 2 && g_gyro_now == 1);
}

static void test_unexpected_mode_table_is_left_alone(void) {
    fresh();
    draw_box(100, 150, 300, 120, 9);
    present_rows(0, PANEL_H);
    cfw_stabilizer *st = &g_ctx.stab;
    table_row(1, 0x01, 0, 10);
    table_row(2, 0x01, 10000, 500);
    configure(STAB_FLAG_ENABLED, 28 * 16, 0, 2);
    stab_tick(&g_ctx);
    assert(st->table_fault == 3 && table_batch(2) == 500 && g_table[16] == 0x01 && g_table[32] == 0x01);
    configure(0, 28 * 16, 0, 2);
    stab_tick(&g_ctx);
    assert(table_batch(2) == 500 && table_batch(1) == 10);
}

static void test_lease_loss_and_cleanup_stop_everything(void) {
    fresh();
    cfw_stabilizer *st = &g_ctx.stab;
    draw_box(100, 150, 300, 120, 9);
    present_rows(0, PANEL_H);
    configure(STAB_FLAG_ENABLED, 28 * 16, 0, 2);
    stab_tick(&g_ctx);
    feed(0, 0, 0, STAB_WARMUP_SAMPLES, 10);
    feed(DPS(20), 0, 0, 10, 10);
    stab_tick(&g_ctx);
    display_task();
    assert(st->fb_dx == 56);

    g_ctx.direct_lease_deadline = g_now - 1;
    uint32_t jobs = g_jobs;
    stab_tick(&g_ctx);
    assert(!st->imu_on && g_compass_stops == 1 && !st->ticking && table_batch(2) == 10);
    assert(st->want_dx == 0 && g_jobs == jobs && !g_ctx.direct_pending);

    g_ctx.direct_active = 0;
    g_ctx.direct_lease_deadline = g_now + 90000;
    memcpy(g_fb, g_shadow, sizeof g_fb);
    present_rows(150, 270);
    expect_glass("new session starts centred");
    assert(st->fb_dx == 0 && st->ticking);
    stab_tick(&g_ctx);
    assert(st->imu_on);

    assert(stub_sem_take(g_sem_handle, 0));
    cfw_stab_cleanup(&g_ctx);
    stub_gate_signal();
    assert(!st->imu_on && g_compass_stops == 2 && st->timer == 0 && g_timer_deletes == 1);
    assert(!(st->core.cfg.flags & STAB_FLAG_ENABLED) && table_batch(2) == 10);
    feed(DPS(50), 0, 0, 20, 10);
    assert(st->core.pos[0] == 0);
}

static void test_left_lens_follows_the_bridge(void) {
    fresh();
    cfw_stabilizer *st = &g_ctx.stab;
    g_side = 2;
    draw_box(100, 150, 300, 120, 9);
    present_rows(0, PANEL_H);
    uint8_t m[20];
    unsigned n = control(m, STAB_FLAG_ENABLED, 0, 2, 40, 30, 0, 20, 2, 448, 448, 0);
    stabilizer_apply_control(m, n);
    stab_tick(&g_ctx);
    assert(!st->imu_on && g_compass_starts == 0 && g_bridge_sends == 0 && st->ticking);

    uint8_t offset[6] = {4, CFW_MESSAGE_RIGHT, 14, 0, 0xf8, 0xff};
    assert(cfw_stab_bridge_received(offset, 6) == 0);
    display_task();
    expect_glass("left follows");
    assert(st->fb_dx == 14 && st->fb_dy == -8 && st->bridge_rx == 1);

    uint8_t far[6] = {4, CFW_MESSAGE_RIGHT, 0xc0, 0xff, 90, 0};
    assert(cfw_stab_bridge_received(far, 6) == 0);
    display_task();
    expect_glass("left clamps");
    assert(st->fb_dx == -40 && st->fb_dy == 30);

    assert(cfw_stab_bridge_received(far, 5) == 0xb);
    far[1] = CFW_MESSAGE_LEFT;
    assert(cfw_stab_bridge_received(far, 6) == 0xa);

    g_side = 1;
    offset[2] = 2;
    assert(cfw_stab_bridge_received(offset, 6) == 0);
    assert(st->want_dx == -40 && st->bridge_rx == 2);

    g_side = 2;
    n = control(m, 0, 0, 2, 40, 30, 0, 20, 2, 448, 448, 0);
    stabilizer_apply_control(m, n);
    assert(cfw_stab_bridge_received(offset, 6) == 0);
    stab_tick(&g_ctx);
    display_task();
    expect_glass("left recentres when switched off");
    assert(st->fb_dx == 0 && st->fb_dy == 0);
}

static uint8_t idle_status(void) {
    uint8_t query[4] = {'G', 'S', 1, 2};
    stabilizer_apply_control(query, sizeof query);
    return g_sent[7 + 60];
}

static void test_blank_panel_and_off_head_hand_the_imu_back(void) {
    fresh();
    cfw_stabilizer *st = &g_ctx.stab;
    configure(STAB_FLAG_ENABLED, 28 * 16, 0, 2);
    stab_tick(&g_ctx);
    assert(!st->imu_on && g_compass_starts == 0 && !st->ticking && idle_status() == 1);

    draw_box(100, 150, 300, 120, 9);
    present_rows(0, PANEL_H);
    assert(st->ticking);
    stab_tick(&g_ctx);
    assert(st->imu_on && g_compass_starts == 1 && st->core.warmup == STAB_WARMUP_SAMPLES);
    feed(0, 0, 0, STAB_WARMUP_SAMPLES, 10);
    feed(DPS(20), 0, 0, 10, 10);
    stab_tick(&g_ctx);
    display_task();
    assert(st->fb_dx == 56 && idle_status() == 0);

    memset(g_shadow, 0, sizeof g_shadow);
    present_rows(0, PANEL_H);
    expect_glass("blank frame");
    stab_tick(&g_ctx);
    assert(!st->imu_on && !st->sampling && g_compass_stops == 1 && table_batch(2) == 10);
    assert(st->fb_dx == 0 && st->want_dx == 0 && !st->ticking && idle_status() == 1);
    int32_t bias = st->core.bias[0];

    draw_box(200, 200, 100, 40, 7);
    present_rows(200, 240);
    assert(st->ticking);
    stab_tick(&g_ctx);
    assert(st->imu_on && g_compass_starts == 2 && st->core.warmup == STAB_RESUME_SAMPLES);
    assert(st->core.bias[0] == bias);

    g_wear = 1;
    stab_tick(&g_ctx);
    assert(!st->imu_on && g_compass_stops == 2 && !st->ticking && idle_status() == 2);
    g_wear = 2;
    cfw_stab_wear_changed(&g_ctx);
    assert(st->ticking);
    stab_tick(&g_ctx);
    assert(st->imu_on && g_compass_starts == 3);

    g_side = 2;
    g_wear = 1;
    assert(idle_status() == 0);
    configure(0, 28 * 16, 0, 2);
    int starts = g_timer_starts;
    cfw_stab_wear_changed(&g_ctx);
    assert(g_timer_starts == starts);
}

static void test_dark_right_lens_keeps_driving_the_left(void) {
    fresh();
    cfw_stabilizer *st = &g_ctx.stab;
    configure(STAB_FLAG_ENABLED, 28 * 16, 0, 2);
    g_ctx.lens.dark = 1;
    present_rows(0, PANEL_H);
    assert(idle_status() == 0);
    stab_tick(&g_ctx);
    assert(st->imu_on && g_compass_starts == 1);
    feed(0, 0, 0, STAB_WARMUP_SAMPLES, 10);
    feed(DPS(20), 0, 0, 10, 10);
    int sends = g_bridge_sends;
    stab_tick(&g_ctx);
    assert(g_bridge_sends == sends + 1 && st->want_dx == 56);

    g_ctx.lens.dark = 0;
    stab_tick(&g_ctx);
    assert(!st->imu_on && idle_status() == 1);

    g_side = 2;
    g_ctx.lens.dark = 1;
    assert(idle_status() == 1);
}

int main(void) {
    test_core_integrates_degrees_to_pixels();
    test_core_travel_limit_and_recenter();
    test_core_learns_gyro_bias();
    test_core_measures_the_sample_period();
    test_core_output_hysteresis_and_lead();
    test_direction_switched_off_returns_to_the_middle();
    test_config_is_clamped();
    test_phone_default_configuration_is_understood();
    test_shifted_copy_matches_reference();
    test_glass_follows_offsets_and_content();
    test_busy_gate_skips_and_coalesced_presents_union();
    test_session_runs_the_imu_and_restores_it();
    test_latency_forgets_an_offset_that_was_taken_back();
    test_compass_is_shared_with_mode_10();
    test_compass_closed_elsewhere_is_reopened();
    test_mode_that_ignores_the_row_is_reapplied_a_few_times();
    test_unexpected_mode_table_is_left_alone();
    test_lease_loss_and_cleanup_stop_everything();
    test_left_lens_follows_the_bridge();
    test_blank_panel_and_off_head_hand_the_imu_back();
    test_dark_right_lens_keeps_driving_the_left();
    printf("PASS: stabilizer filter, shifted copy, dirty rows, IMU ownership, lease loss, the lens bridge and idle hand-back\n");
    return 0;
}

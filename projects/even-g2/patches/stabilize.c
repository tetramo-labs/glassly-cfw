#include <stdint.h>
#include "cfw_context.h"
#include "stabilize.h"

typedef void (*stab_fixed_fn)(const int32_t *fixed, void *out, uint32_t shift, uint32_t count);
typedef int (*stab_set_mode_fn)(uint32_t mode);
typedef int (*stab_send_fn)(int type, int sid, unsigned char *buf, unsigned len);

#ifndef STAB_HOST_TEST
#define STAB_FW_FIXED_TO_FLOAT ((stab_fixed_fn)0x004b93ddU)
#define STAB_FW_HUB_SET_MODE   ((stab_set_mode_fn)0x004baa41U)
#define STAB_FW_SEND           ((stab_send_fn)0x0047ef05U)
#define STAB_FW_COMPASS_OPEN   (*(volatile uint32_t *)0x200779d8U)
#define STAB_FW_IMU_MODE       (*(volatile uint8_t *)0x20078467U)
#define STAB_FW_MODE_TABLE     ((volatile uint8_t *)0x20000ec0U)
#define STAB_FW_BATCH_NOW      (*(volatile uint16_t *)0x20078374U)
#define STAB_FW_GYRO_NOW       (*(volatile uint8_t *)0x20005518U)
#define STAB_FW_WEAR_STATUS    FW_WEAR_STATUS
#endif

#define STAB_CONTROL_VERSION   1u
#define STAB_OP_CONFIGURE      1u
#define STAB_OP_QUERY          2u
#define STAB_STATUS_LEN        61u
#define STAB_KICK_MS           1u
#define STAB_BRIDGE_KIND       4u
#define STAB_BRIDGE_LEN        6u
#define STAB_ROW_SIZE          16u
#define STAB_ROW_GYRO          0x02u
#define STAB_ROW_PERIOD_MAX    40000u
#define STAB_ROW_BATCH_MAX     64u
#define STAB_SAMPLE_GAP_MS     250u
#define STAB_IMU_CHECK_MS      1000u
#define STAB_RESEND_TICKS      25u
#define STAB_REAPPLY_LIMIT     3u
#define STAB_WEAR_OFF          1u
#define STAB_IDLE_BLANK        0x01u
#define STAB_IDLE_OFF_HEAD     0x02u
#define STAB_COLD              __attribute__((noinline, minsize))

static uint32_t stab_period(const cfw_stabilizer *st) {
    return st->core.cfg.period_ms ? st->core.cfg.period_ms : STAB_PERIOD_DEFAULT_MS;
}

static int stab_lease_live(const customCfwContext *ctx) {
    uint32_t deadline = __atomic_load_n(&ctx->direct_lease_deadline, __ATOMIC_RELAXED);
    return cfw_display_lease_live(deadline, FW_MS_TICK);
}

static uint8_t stab_idle(const customCfwContext *ctx) {
    uint8_t why = 0u;
    uint32_t side = FW_SIDE();
    if (ctx->stab.ext_top >= ctx->stab.ext_bot && !(side == 1u && ctx->lens.dark)) why |= STAB_IDLE_BLANK;
    if (side == 1u && STAB_FW_WEAR_STATUS() == STAB_WEAR_OFF) why |= STAB_IDLE_OFF_HEAD;
    return why;
}

static volatile uint8_t *stab_row(unsigned index) {
    return STAB_FW_MODE_TABLE + (index + 1u) * STAB_ROW_SIZE;
}

STAB_COLD static void stab_patch_rows(customCfwContext *ctx) {
    cfw_stabilizer *st = &ctx->stab;
    if (st->rows_patched) return;
    st->table_fault = 0u;
    for (unsigned i = 0; i < 2u; i++) {
        volatile uint8_t *row = stab_row(i);
        uint32_t period = *(volatile uint32_t *)(void *)(row + 4);
        uint32_t batch = *(volatile uint32_t *)(void *)(row + 12);
        st->saved_flags[i] = row[0];
        st->saved_batch[i] = batch;
        if (period == 0u || period > STAB_ROW_PERIOD_MAX || batch == 0u || batch > STAB_ROW_BATCH_MAX) {
            st->table_fault |= (uint8_t)(1u << i);
            continue;
        }
        row[0] = (uint8_t)(row[0] | STAB_ROW_GYRO);
        if (!(st->core.cfg.flags & STAB_FLAG_STOCK_BATCH) && st->core.cfg.batch < batch)
            *(volatile uint32_t *)(void *)(row + 12) = st->core.cfg.batch;
    }
    st->rows_patched = 1u;
}

STAB_COLD static void stab_restore_rows(customCfwContext *ctx) {
    cfw_stabilizer *st = &ctx->stab;
    if (!st->rows_patched) return;
    for (unsigned i = 0; i < 2u; i++) {
        volatile uint8_t *row = stab_row(i);
        if (st->table_fault & (1u << i)) continue;
        row[0] = st->saved_flags[i];
        *(volatile uint32_t *)(void *)(row + 12) = st->saved_batch[i];
    }
    st->rows_patched = 0u;
}

static void stab_reapply_mode(void) {
    uint32_t mode = STAB_FW_IMU_MODE;
    if (mode == 1u || mode == 2u) STAB_FW_HUB_SET_MODE(mode);
}

static int stab_mode_matches_row(void) {
    uint32_t mode = STAB_FW_IMU_MODE;
    if (mode != 1u && mode != 2u) return 1;
    volatile uint8_t *row = STAB_FW_MODE_TABLE + mode * STAB_ROW_SIZE;
    return STAB_FW_BATCH_NOW == (uint16_t)*(volatile uint32_t *)(void *)(row + 12) &&
           (STAB_FW_GYRO_NOW != 0u) == ((row[0] & STAB_ROW_GYRO) != 0u);
}

static void stab_open_compass(cfw_stabilizer *st) {
    if (FW_COMPASS_START() == 0) st->imu_owned = 1u;
    if (st->imu_starts != 0xffu) st->imu_starts++;
}

STAB_COLD static void stab_imu_start(customCfwContext *ctx) {
    cfw_stabilizer *st = &ctx->stab;
    stab_patch_rows(ctx);
    if (STAB_FW_COMPASS_OPEN == 0u) stab_open_compass(st);
    else stab_reapply_mode();
    stab_begin(&st->core);
    st->reapplies = 0u;
    st->imu_check_tick = FW_MS_TICK;
    st->last_sample_tick = st->imu_check_tick;
    st->imu_on = 1u;
    st->sampling = 1u;
}

STAB_COLD static void stab_imu_stop(customCfwContext *ctx) {
    cfw_stabilizer *st = &ctx->stab;
    st->sampling = 0u;
    if (!st->imu_on) return;
    st->imu_on = 0u;
    stab_restore_rows(ctx);
    if (st->imu_owned && !ctx->compass_forward) FW_COMPASS_STOP();
    else if (STAB_FW_COMPASS_OPEN != 0u) stab_reapply_mode();
    st->imu_owned = 0u;
}

STAB_COLD static int cfw_compass_release(customCfwContext *ctx) {
    if (ctx->stab.imu_on) {
        ctx->stab.imu_owned = 1u;
        return 0;
    }
    return FW_COMPASS_STOP();
}

__attribute__((used, noinline)) void stab_gyro_capture(const int32_t *fixed, void *out,
                                                       uint32_t shift, uint32_t count) {
    STAB_FW_FIXED_TO_FLOAT(fixed, out, shift, count);
    customCfwContext *ctx = peekCustomCfwContext();
    if (ctx == 0 || !ctx->stab.sampling || count != 3u) return;
    cfw_stabilizer *st = &ctx->stab;
    uint32_t now = FW_MS_TICK;
    stab_sample(&st->core, fixed, now);
    st->last_sample_tick = now;
    uint32_t timer = st->timer;
    if (timer != 0u && st->kick_tick != now) {
        st->kick_tick = now;
        FW_TIMER_START(timer, STAB_KICK_MS);
    }
}

STAB_COLD static void stab_bridge_send(cfw_stabilizer *st) {
    uint8_t envelope[STAB_BRIDGE_LEN];
    envelope[0] = (uint8_t)STAB_BRIDGE_KIND;
    envelope[1] = (uint8_t)CFW_MESSAGE_RIGHT;
    envelope[2] = (uint8_t)st->want_dx; envelope[3] = (uint8_t)((uint16_t)st->want_dx >> 8);
    envelope[4] = (uint8_t)st->want_dy; envelope[5] = (uint8_t)((uint16_t)st->want_dy >> 8);
    if (CFW_BRIDGE_SEND(CFW_MESSAGE_SID, envelope, sizeof(envelope), 0) == 0) st->bridge_tx++;
    st->resend = 0u;
}

STAB_COLD static void stab_halt(customCfwContext *ctx) {
    cfw_stabilizer *st = &ctx->stab;
    int was_on = st->imu_on != 0u;
    stab_imu_stop(ctx);
    stab_recenter(&st->core);
    st->want_dx = 0;
    st->want_dy = 0;
    st->offset_timed = 0u;
    if (was_on) stab_bridge_send(st);
}

STAB_COLD static void stab_drive(customCfwContext *ctx) {
    cfw_stabilizer *st = &ctx->stab;
    uint32_t now = FW_MS_TICK;
    if (!st->imu_on) {
        stab_imu_start(ctx);
    } else if (now - st->imu_check_tick >= STAB_IMU_CHECK_MS) {
        st->imu_check_tick = now;
        if (STAB_FW_COMPASS_OPEN == 0u) {
            stab_open_compass(st);
        } else if (!stab_mode_matches_row() && st->reapplies < STAB_REAPPLY_LIMIT) {
            st->reapplies++;
            stab_reapply_mode();
        }
    }
    if (now - st->last_sample_tick > STAB_SAMPLE_GAP_MS) stab_settle(&st->core);
    int16_t dx, dy;
    int changed = stab_output(&st->core, &dx, &dy);
    st->want_dx = dx;
    st->want_dy = dy;
    if (changed && !st->offset_timed) {
        st->offset_tick = st->last_sample_tick;
        st->offset_timed = 1u;
    }
    if (changed || ++st->resend >= STAB_RESEND_TICKS) stab_bridge_send(st);
}

STAB_COLD static void stab_apply(customCfwContext *ctx) {
    cfw_stabilizer *st = &ctx->stab;
    if (st->want_dx == st->fb_dx && st->want_dy == st->fb_dy) {
        st->offset_timed = 0u;
        return;
    }
    if (ctx->direct_pending && st->waited != 0xffffu) st->waited++;
    if (!ctx->direct_active || ctx->direct_pending || ctx->cache_lost) return;
    void *sem = FW_DISPLAY_SEM;
    if (sem == 0 || !FW_SEM_TAKE(sem, 0)) {
        st->skipped++;
        return;
    }
    const uint8_t *shadow = ctx->framebuffer_shadow;
    if (shadow == 0 || !ctx->direct_active || ctx->direct_pending || !stab_lease_live(ctx)) {
        FW_DISPLAY_SIGNAL();
        return;
    }
    if (st->ext_top >= st->ext_bot) {
        st->fb_dx = st->want_dx;
        st->fb_dy = st->want_dy;
        FW_DISPLAY_SIGNAL();
        return;
    }
    cfw_rectlist rl;
    rl.n = 0;
    rl.direct_submitted = 0;
    rl.sleep_blank = 0;
    rl.direct_failed = 0;
    cfw_present_rows(ctx, shadow, (uint16_t)PANEL_H, 0u, &rl);
    if (rl.direct_submitted) st->presents++;
    else FW_DISPLAY_SIGNAL();
}

__attribute__((minsize)) void stab_tick(void *arg) {
    customCfwContext *ctx = (customCfwContext *)arg;
    if (ctx == 0 || ctx->magic != CFW_CTX_MAGIC || ctx->stab.timer == 0u) return;
    cfw_stabilizer *st = &ctx->stab;
    st->ticking = 0u;
    int live = stab_lease_live(ctx);
    int enabled = live && (st->core.cfg.flags & STAB_FLAG_ENABLED) && !stab_idle(ctx);
    if (!enabled) stab_halt(ctx);
    else if (FW_SIDE() == 1u) stab_drive(ctx);
    if (live) stab_apply(ctx);
    enabled = enabled && (st->core.cfg.flags & STAB_FLAG_ENABLED);
    if (!enabled && st->imu_on) stab_halt(ctx);
    uint32_t timer = st->timer;
    if (timer != 0u && (enabled || (live && (st->want_dx != st->fb_dx || st->want_dy != st->fb_dy)))) {
        st->ticking = 1u;
        FW_TIMER_START(timer, stab_period(st));
    }
}

STAB_COLD static void stab_wake(customCfwContext *ctx) {
    cfw_stabilizer *st = &ctx->stab;
    if (st->ticking) return;
    if (st->timer == 0u) st->timer = FW_TIMER_NEW(CFW_FN_ADDR(stab_tick), 0, ctx, 0);
    if (st->timer == 0u) return;
    st->ticking = 1u;
    FW_TIMER_START(st->timer, stab_period(st));
}

STAB_COLD static void cfw_stab_wear_changed(customCfwContext *ctx) {
    if (ctx->magic == CFW_CTX_MAGIC && (ctx->stab.core.cfg.flags & STAB_FLAG_ENABLED)) stab_wake(ctx);
}

STAB_COLD static void cfw_stab_job(customCfwContext *ctx, uint16_t *top, uint16_t *bot) {
    cfw_stabilizer *st = &ctx->stab;
    if (!ctx->direct_active && !ctx->direct_pending) {
        st->ext_top = (uint16_t)PANEL_H;
        st->ext_bot = 0u;
        st->fb_dx = 0;
        st->fb_dy = 0;
    }
    int32_t t = *top, b = *bot;
    if (t < b) {
        if (t < st->ext_top) st->ext_top = (uint16_t)t;
        if (b > st->ext_bot) st->ext_bot = (uint16_t)b;
        if (t == 0 && b >= (int32_t)PANEL_H) st->job_full = 1u;
    }
    int32_t dx = st->want_dx, dy = st->want_dy;
    int32_t lo = (int32_t)PANEL_H, hi = 0;
    if (t < b) {
        lo = t + dy;
        hi = b + dy;
    }
    if ((dx != st->fb_dx || dy != st->fb_dy) && st->ext_top < st->ext_bot) {
        int32_t least = dy < st->fb_dy ? dy : st->fb_dy;
        int32_t most = dy > st->fb_dy ? dy : st->fb_dy;
        if (st->ext_top + least < lo) lo = st->ext_top + least;
        if (st->ext_bot + most > hi) hi = st->ext_bot + most;
    }
    if (lo < 0) lo = 0;
    if (hi > (int32_t)PANEL_H) hi = (int32_t)PANEL_H;
    if (hi < 0) hi = 0;
    if (lo > (int32_t)PANEL_H) lo = (int32_t)PANEL_H;
    st->job_dx = (int16_t)dx;
    st->job_dy = (int16_t)dy;
    *top = (uint16_t)lo;
    *bot = (uint16_t)hi;
    if (st->core.cfg.flags & STAB_FLAG_ENABLED) stab_wake(ctx);
}

static int cfw_stab_shifted(const customCfwContext *ctx) {
    return ctx->stab.job_dx != 0 || ctx->stab.job_dy != 0;
}

__attribute__((noinline)) static void stab_shift_row(uint32_t *dst, const uint32_t *src, int32_t bytes) {
    int32_t words = (int32_t)(PANEL_STRIDE / 4u);
    int32_t distance = bytes < 0 ? -bytes : bytes;
    int32_t whole = distance >> 2;
    uint32_t bits = (uint32_t)(distance & 3) * 8u;
    #pragma clang loop unroll(disable)
    #pragma clang loop vectorize(disable)
    for (int32_t i = 0; i < words; i++) {
        int32_t near = bytes < 0 ? i + whole : i - whole;
        int32_t far = bytes < 0 ? near + 1 : near - 1;
        uint32_t a = near >= 0 && near < words ? src[near] : 0u;
        uint32_t b = far >= 0 && far < words ? src[far] : 0u;
        if (bits == 0u) dst[i] = a;
        else if (bytes < 0) dst[i] = (a >> bits) | (b << (32u - bits));
        else dst[i] = (a << bits) | (b >> (32u - bits));
    }
}

__attribute__((noinline)) static void cfw_stab_copy_rows(const customCfwContext *ctx, uint8_t *fb, const uint8_t *shadow,
                               uint32_t top, uint32_t bot) {
    int32_t bytes = ctx->stab.job_dx / 2, dy = ctx->stab.job_dy;
    for (uint32_t y = top; y < bot; y++) {
        uint32_t *dst = (uint32_t *)(void *)(fb + y * PANEL_STRIDE);
        int32_t from = (int32_t)y - dy;
        if (from < 0 || from >= (int32_t)PANEL_H) {
            #pragma clang loop unroll(disable)
            for (uint32_t i = 0; i < PANEL_STRIDE / 4u; i++) dst[i] = 0u;
            continue;
        }
        stab_shift_row(dst, (const uint32_t *)(const void *)(shadow + (uint32_t)from * PANEL_STRIDE), bytes);
    }
}

__attribute__((noinline)) static void cfw_stab_copied(customCfwContext *ctx, const uint8_t *shadow) {
    cfw_stabilizer *st = &ctx->stab;
    int full = st->job_full != 0u;
    if (st->offset_timed && (st->fb_dx != st->job_dx || st->fb_dy != st->job_dy)) {
        uint32_t elapsed = FW_MS_TICK - st->offset_tick;
        st->latency_last = (uint8_t)(elapsed > 255u ? 255u : elapsed);
        if (st->latency_last > st->latency_max) st->latency_max = st->latency_last;
        st->offset_timed = 0u;
    }
    st->fb_dx = st->job_dx;
    st->fb_dy = st->job_dy;
    st->job_full = 0u;
    if (!full || !(st->core.cfg.flags & STAB_FLAG_ENABLED)) return;
    const uint32_t *words = (const uint32_t *)(const void *)shadow;
    uint32_t count = PANEL_BYTES / 4u, per_row = PANEL_STRIDE / 4u;
    uint32_t first = 0u, last = count;
    #pragma clang loop unroll(disable)
    while (first < count && words[first] == 0u) first++;
    #pragma clang loop unroll(disable)
    while (last > first && words[last - 1u] == 0u) last--;
    if (first == count) {
        st->ext_top = (uint16_t)PANEL_H;
        st->ext_bot = 0u;
        return;
    }
    st->ext_top = (uint16_t)(first / per_row);
    st->ext_bot = (uint16_t)((last + per_row - 1u) / per_row);
}

STAB_COLD static uint32_t cfw_stab_bridge_received(const uint8_t *data, uint32_t length) {
    if (length != STAB_BRIDGE_LEN) return 0xbu;
    if (data[1] != CFW_MESSAGE_RIGHT) return 0xau;
    customCfwContext *ctx = peekCustomCfwContext();
    if (ctx == 0 || FW_SIDE() != 2u) return 0;
    cfw_stabilizer *st = &ctx->stab;
    st->bridge_rx++;
    if (!(st->core.cfg.flags & STAB_FLAG_ENABLED) || !stab_lease_live(ctx)) return 0;
    int32_t dx = (int16_t)((uint16_t)data[2] | ((uint16_t)data[3] << 8));
    int32_t dy = (int16_t)((uint16_t)data[4] | ((uint16_t)data[5] << 8));
    st->want_dx = (int16_t)(stab_clamp_s(dx, st->core.cfg.max_h) & ~1);
    st->want_dy = (int16_t)stab_clamp_s(dy, st->core.cfg.max_v);
    stab_apply(ctx);
    stab_wake(ctx);
    return 0;
}

STAB_COLD static void cfw_stab_cleanup(customCfwContext *ctx) {
    cfw_stabilizer *st = &ctx->stab;
    st->core.cfg.flags = 0u;
    stab_halt(ctx);
    st->fb_dx = 0;
    st->fb_dy = 0;
    st->ticking = 0u;
    if (st->timer) {
        FW_TIMER_STOP(st->timer);
        if (FW_TIMER_DELETE(st->timer) == 0) st->timer = 0u;
    }
}

static void stab_put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static void stab_put_scaled(uint8_t *p, int32_t v, unsigned shift) {
    stab_put16(p, (uint32_t)stab_clamp_s(v >> shift, 32767));
}

STAB_COLD static void stab_push_status(customCfwContext *ctx) {
    cfw_stabilizer *st = &ctx->stab;
    uint8_t *p = st->notify_buf;
    uint8_t *b = p + 7;
    uint32_t mode = STAB_FW_IMU_MODE;
    p[0] = 0x08; p[1] = 0x03;
    p[2] = 0x10; p[3] = 0x00;
    p[4] = 0xba; p[5] = 0x08;
    p[6] = (uint8_t)STAB_STATUS_LEN;
    b[0] = 'G'; b[1] = 'S'; b[2] = (uint8_t)STAB_CONTROL_VERSION;
    b[3] = (uint8_t)((st->core.cfg.flags & STAB_FLAG_ENABLED) |
                     (stab_lease_live(ctx) ? 0x02u : 0u) | (st->imu_on ? 0x04u : 0u) |
                     (st->imu_owned ? 0x08u : 0u) | (st->rows_patched ? 0x10u : 0u) |
                     (STAB_FW_COMPASS_OPEN != 0u ? 0x20u : 0u) | (st->ticking ? 0x40u : 0u) |
                     (st->sampling ? 0x80u : 0u));
    b[4] = (uint8_t)FW_SIDE();
    b[5] = (uint8_t)mode;
    b[6] = (uint8_t)STAB_FW_BATCH_NOW;
    b[7] = st->table_fault;
    stab_write_config(&st->core.cfg, b + 8);
    stab_put16(b + 24, st->core.sample_us);
    stab_put16(b + 26, st->core.samples);
    stab_put16(b + 28, st->core.samples >> 16);
    stab_put16(b + 30, st->presents);
    stab_put16(b + 32, st->skipped);
    stab_put16(b + 34, st->bridge_tx);
    stab_put16(b + 36, st->bridge_rx);
    stab_put16(b + 38, (uint16_t)st->fb_dx);
    stab_put16(b + 40, (uint16_t)st->fb_dy);
    for (unsigned i = 0; i < 3u; i++) {
        stab_put_scaled(b + 42 + i * 2u, st->core.peak[i], 12);
        stab_put_scaled(b + 48 + i * 2u, st->core.bias[i], 8);
        st->core.peak[i] = 0;
    }
    b[54] = st->imu_starts;
    b[55] = (uint8_t)(st->reapplies | (STAB_FW_GYRO_NOW != 0u ? 0x80u : 0u));
    b[56] = st->latency_last;
    b[57] = st->latency_max;
    stab_put16(b + 58, st->waited);
    b[60] = stab_idle(ctx);
    st->latency_max = 0u;
    STAB_FW_SEND(1, 9, p, 7u + STAB_STATUS_LEN);
}

__attribute__((minsize)) void stabilizer_apply_control(const uint8_t *data, uint32_t len) {
    if (len < 4u || data[0] != 'G' || data[1] != 'S' || data[2] != STAB_CONTROL_VERSION) return;
    customCfwContext *ctx = getCustomCfwContext();
    if (ctx == 0) return;
    cfw_stabilizer *st = &ctx->stab;
    if (data[3] == STAB_OP_CONFIGURE) {
        stab_config next;
        if (!stab_parse_config(&next, data + 4, len - 4u)) return;
        int rebatch = (next.flags & STAB_FLAG_ENABLED) &&
                      (next.batch != st->core.cfg.batch ||
                       ((next.flags ^ st->core.cfg.flags) & STAB_FLAG_STOCK_BATCH));
        st->sampling = 0u;
        stab_configure(&st->core, &next);
        if (st->imu_on && rebatch) {
            stab_restore_rows(ctx);
            stab_patch_rows(ctx);
            stab_reapply_mode();
        }
        st->sampling = st->imu_on;
        stab_wake(ctx);
    } else if (data[3] != STAB_OP_QUERY) {
        return;
    }
    stab_push_status(ctx);
}

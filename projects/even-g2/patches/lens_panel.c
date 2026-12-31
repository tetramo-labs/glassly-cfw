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
#define LENS_OP_SLEEP        3u
#define LENS_IDLE_MS         2000u
#define LENS_CHECK_MS        1000u
#define LENS_REASSERT_MS     2000u
#define LENS_STATUS_LEN      9u
#define LENS_COLD            __attribute__((noinline, minsize))

void lens_tick(void *arg);
static void power_light_resume(customCfwContext *ctx);

static uint8_t lens_bit(void) {
    return FW_SIDE() == 2u ? (uint8_t)CFW_MESSAGE_LEFT : (uint8_t)CFW_MESSAGE_RIGHT;
}

static int lens_lease_live(const cfw_lens_panel *lp) {
    uint32_t deadline = lp->lease_deadline;
    return cfw_display_lease_live(deadline, FW_MS_TICK);
}

LENS_COLD static void lens_timer_init(customCfwContext *ctx) {
    uint32_t *slot = &ctx->lens.timer;
    if (__atomic_load_n(slot, __ATOMIC_ACQUIRE)) return;
    uint32_t timer = FW_TIMER_NEW(CFW_FN_ADDR(lens_tick), 0, ctx, 0);
    uint32_t empty = 0;
    if (timer && !__atomic_compare_exchange_n(slot, &empty, timer, 0, __ATOMIC_RELEASE, __ATOMIC_RELAXED))
        FW_TIMER_DELETE(timer);
}

LENS_COLD static int lens_arm(customCfwContext *ctx) {
    cfw_lens_panel *lp = &ctx->lens;
    if (!lp->ticking && lp->timer)
        lp->ticking = FW_TIMER_START(lp->timer, LENS_CHECK_MS) == 0;
    return lp->ticking;
}

LENS_COLD static void lens_power_down(cfw_lens_panel *lp) {
    if (LENS_FW_PANEL_STATE() != 1) return;
    if (lp->powered_down && (uint32_t)(FW_MS_TICK - lp->down_tick) < LENS_REASSERT_MS) return;
    if (LENS_FW_PANEL_OFF() == 0) {
        lp->powered_down = 1u;
        lp->downs++;
    }
    lp->down_tick = FW_MS_TICK;
}

LENS_COLD static int lens_restore(customCfwContext *ctx, int presenting) {
    cfw_lens_panel *lp = &ctx->lens;
    if (lp->dark || !lp->powered_down) return 1;
    lp->full = 1u;
    if (LENS_FW_PANEL_STATE() == 0) {
        if (FW_SIDE() == 1u && FW_WEAR_STATUS() == 1u &&
            !(presenting && cfw_display_lease_live(ctx->direct_lease_deadline, FW_MS_TICK))) return 1;
        if (LENS_FW_PANEL_ON() != 0) return 0;
        power_light_resume(ctx);
        lp->waking = 1u;
        lp->ups++;
    } else if ((uint32_t)(FW_MS_TICK - lp->down_tick) < LENS_CHECK_MS) {
        return 0;
    }
    lp->powered_down = 0u;
    return 1;
}

LENS_COLD static int lens_resume(customCfwContext *ctx, int presenting) {
    if (!ctx->lens.idle && !ctx->lens.pending_blank && !ctx->lens.powered_down) return 1;
    ctx->lens.idle = 0u;
    ctx->lens.pending_blank = 0u;
    return lens_restore(ctx, presenting);
}

static int lens_idle_end(customCfwContext *ctx) {
    return lens_resume(ctx, 0);
}

LENS_COLD static int lens_black_keyframe(const uint8_t *buf) {
    const uint32_t *words = (const uint32_t *)(const void *)buf;
    #pragma clang loop unroll(disable)
    for (uint32_t i = 0; i < PANEL_BYTES / 4u; i++)
        if (words[i]) return 0;
    return 1;
}

LENS_COLD static int lens_prepare(customCfwContext *ctx, int blank) {
    cfw_lens_panel *lp = &ctx->lens;
    if (!blank || !ctx->diag_hide || lp->sleep_disabled || !lp->timer ||
        !cfw_display_lease_live(ctx->direct_lease_deadline, FW_MS_TICK))
        return lens_resume(ctx, !blank);
    lp->pending_blank = 1u;
    return 1;
}

LENS_COLD static void lens_copied(customCfwContext *ctx) {
    cfw_lens_panel *lp = &ctx->lens;
    if (!lp->pending_blank) return;
    lp->pending_blank = 0u;
    if (!lp->idle && !lp->sleep_disabled && cfw_display_lease_live(ctx->direct_lease_deadline, FW_MS_TICK)) {
        lp->linked = ble_phone_linked();
        lp->idle_since = FW_MS_TICK;
        lp->idle = 1u;
        if (!lens_arm(ctx)) lens_idle_end(ctx);
    }
}

LENS_COLD static void lens_light(customCfwContext *ctx) {
    cfw_lens_panel *lp = &ctx->lens;
    lp->lease_deadline = 0u;
    if (!lp->dark) return;
    lp->dark = 0u;
    lp->blank = 0u;
    lp->full = 1u;
    if (!lp->idle) lens_restore(ctx, 0);
}

LENS_COLD static void lens_darken(customCfwContext *ctx) {
    cfw_lens_panel *lp = &ctx->lens;
    lens_timer_init(ctx);
    if (!lens_arm(ctx)) return;
    lp->lease_deadline = FW_MS_TICK + CFW_DISPLAY_LEASE_MS;
    if (!lp->dark) {
        lp->blank = 0u;
        lp->full = 0u;
        lp->dark = 1u;
        lens_power_down(lp);
    }
}

__attribute__((minsize)) void lens_tick(void *arg) {
    customCfwContext *ctx = (customCfwContext *)arg;
    if (ctx == 0 || ctx->magic != CFW_CTX_MAGIC || ctx->ctx_size != sizeof(*ctx)) return;
    cfw_lens_panel *lp = &ctx->lens;
    lp->ticking = 0u;
    if (lp->dark && !lens_lease_live(lp)) {
        lp->mask = 0u;
        lens_light(ctx);
    }
    if (lp->idle && (!ctx->direct_active || !ctx->diag_hide || (lp->linked && !ble_phone_linked()) ||
        !cfw_display_lease_live(ctx->direct_lease_deadline, FW_MS_TICK))) lens_idle_end(ctx);
    if (!lp->dark && !lp->idle && lens_restore(ctx, 0)) return;
    if (!lens_arm(ctx)) {
        lens_idle_end(ctx);
        lens_light(ctx);
        return;
    }
    if (lp->dark) {
        lens_power_down(lp);
    } else if (lp->idle && (uint32_t)(FW_MS_TICK - lp->idle_since) >= LENS_IDLE_MS &&
               LENS_FW_PANEL_STATE() == 1) {
        void *sem = FW_DISPLAY_SEM;
        if (!sem || !FW_SEM_TAKE(sem, 0)) return;
        if (lp->idle && !lp->dark && !ctx->direct_pending && ctx->direct_active && ctx->diag_hide &&
            (uint32_t)(FW_MS_TICK - lp->idle_since) >= LENS_IDLE_MS &&
            cfw_display_lease_live(ctx->direct_lease_deadline, FW_MS_TICK)) lens_power_down(lp);
        FW_DISPLAY_SIGNAL();
    }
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
        if (fb != 0) {
            ctx->direct_active = 1;
            lens_copied(ctx);
        }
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
                     (lp->ticking ? 0x10u : 0u) | (lp->idle ? 0x20u : 0u) |
                     (lp->sleep_disabled ? 0x40u : 0u));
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
    } else if (data[3] == LENS_OP_SLEEP && len == 5u && data[4] <= 1u) {
        ctx->lens.sleep_disabled = !data[4];
        if (!data[4]) lens_idle_end(ctx);
    } else if (data[3] != LENS_OP_QUERY) {
        return;
    }
    lens_push_status(ctx);
}

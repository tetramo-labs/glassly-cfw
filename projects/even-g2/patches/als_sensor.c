#include <stdint.h>
#include "cfw_context.h"

typedef int      (*als_read_fn)(uint32_t *out);
typedef void     (*als_ring_push_fn)(uint32_t v);
typedef uint32_t (*als_ring_peak_fn)(void);
typedef void     (*als_target_fn)(uint32_t peak);
typedef void     (*als_timer_start_fn)(uint32_t ms);
typedef int      (*als_hub_func_fn)(uint32_t func_id);
typedef int      (*als_send_fn)(int type, int sid, unsigned char *buf, unsigned len);
typedef void     (*als_hub_handler_fn)(void *msg);

#define ALS_FW_READ        ((als_read_fn)0x004c23a3U)
#define ALS_FW_RING_PUSH   ((als_ring_push_fn)0x004c1d0dU)
#define ALS_FW_RING_PEAK   ((als_ring_peak_fn)0x004c1e6bU)
#define ALS_FW_TARGET      ((als_target_fn)0x004c2097U)
#define ALS_FW_TIMER_START ((als_timer_start_fn)0x004ba8e9U)
#define ALS_FW_FUNC_OPEN   ((als_hub_func_fn)0x004baf07U)
#define ALS_FW_FUNC_CLOSE  ((als_hub_func_fn)0x004baf81U)
#define ALS_FW_SEND        ((als_send_fn)0x0047ef05U)
#define ALS_FW_SIDE        ((lens_side_fn)0x00465d4dU)

#define ALS_HUB_FUNC_ID    4u
#define ALS_HUB_MSG_ID     8u
#define ALS_HUB_TABLE      0x20004484U
#define ALS_HUB_TABLE_N    10u

#define ALS_OPENED     (*(volatile uint32_t *)0x20077448U)
#define ALS_STATUS     (*(volatile uint32_t *)0x2007744cU)
#define ALS_VALUE      (*(volatile uint32_t *)0x20077464U)
#define ALS_PEAK       (*(volatile uint32_t *)0x20077468U)
#define ALS_GEAR       (*(volatile uint32_t *)0x2007746cU)
#define ALS_TARGET     (*(volatile uint32_t *)0x20077474U)
#define ALS_SCALE_Q10  (*(volatile uint32_t *)0x20000068U)
#define ALS_SETTINGS   ((volatile uint8_t *)0x20075e08U)

#define ALS_STATUS_POLLING 3u
#define ALS_INTERVAL_MIN   100u
#define ALS_INTERVAL_MAX   5000u
#define ALS_INTERVAL_DEFAULT 500u

#define ALS_PROTO_VERSION  1u
#define ALS_REPORT_FIELD   105u
#define ALS_REPORT_LEN     24u
#define ALS_REASON_QUERY   0u
#define ALS_REASON_START   1u
#define ALS_REASON_POLL    2u
#define ALS_REASON_STOP    3u
#define ALS_START_FLAG_LEASE 0x01u

void als_hub_handler(void *msg);

static void als_wr32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

static volatile uint32_t *als_hub_entry(void) {
    for (uint32_t i = 0; i < ALS_HUB_TABLE_N; i++) {
        volatile uint8_t *e = (volatile uint8_t *)(ALS_HUB_TABLE + i * 8u);
        if (*(volatile uint16_t *)e != ALS_HUB_MSG_ID) continue;
        volatile uint32_t *fn = (volatile uint32_t *)(e + 4);
        uint32_t v = *fn;
        if ((v & 1u) == 0 || v < 0x00438000U || v >= 0x00800000U) return 0;
        return fn;
    }
    return 0;
}

static void als_send_report(customCfwContext *ctx, uint8_t reason) {
    if (ALS_FW_SIDE() != 1) return;
    unsigned char p[7 + ALS_REPORT_LEN];
    p[0] = 0x08; p[1] = 0x03;
    p[2] = 0x10; p[3] = 0x00;
    p[4] = 0xCA; p[5] = 0x06;
    p[6] = ALS_REPORT_LEN;
    unsigned char *b = p + 7;
    uint8_t flags = 0;
    if (ALS_OPENED) flags |= 0x01u;
    if (ctx->als_hooked) flags |= 0x02u;
    if (ALS_SETTINGS[2]) flags |= 0x04u;
    if (ctx->als_read_ok) flags |= 0x08u;
    b[0] = 'A'; b[1] = 'L'; b[2] = ALS_PROTO_VERSION; b[3] = reason;
    b[4] = flags;
    b[5] = (unsigned char)ALS_STATUS;
    als_wr32(b + 6, ALS_VALUE);
    als_wr32(b + 10, ALS_PEAK);
    uint32_t target = ALS_TARGET;
    b[14] = (unsigned char)target; b[15] = (unsigned char)(target >> 8);
    b[16] = ALS_SETTINGS[1];
    b[17] = (unsigned char)ALS_GEAR;
    uint32_t scale = ALS_SCALE_Q10;
    b[18] = (unsigned char)scale; b[19] = (unsigned char)(scale >> 8);
    als_wr32(b + 20, FW_MS_TICK);
    ctx->als_last_reported = ALS_VALUE;
    ctx->als_last_report_tick = FW_MS_TICK;
    ALS_FW_SEND(1, 9, p, (unsigned)sizeof(p));
}

static void als_passive_stop(customCfwContext *ctx, uint8_t reason) {
    int was_hooked = ctx->als_hooked != 0;
    if (was_hooked) {
        volatile uint32_t *fn = als_hub_entry();
        if (fn && *fn == (uint32_t)&als_hub_handler && ctx->als_orig_handler)
            *fn = ctx->als_orig_handler;
        ctx->als_hooked = 0;
    }
    if (ctx->als_opened_by_cfw) {
        ctx->als_opened_by_cfw = 0;
        if (ALS_SETTINGS[2] == 0 && ALS_OPENED) ALS_FW_FUNC_CLOSE(ALS_HUB_FUNC_ID);
    }
    if (was_hooked) als_send_report(ctx, reason);
}

static int als_lease_lapsed(customCfwContext *ctx) {
    if ((ctx->als_flags & ALS_START_FLAG_LEASE) == 0) return 0;
    return !cfw_display_lease_live(ctx->direct_lease_deadline, FW_MS_TICK);
}

void als_hub_handler(void *msg) {
    customCfwContext *ctx = peekCustomCfwContext();
    if (ctx == 0 || !ctx->als_hooked) {
        if (ctx && ctx->als_orig_handler) ((als_hub_handler_fn)ctx->als_orig_handler)(msg);
        return;
    }
    if (als_lease_lapsed(ctx)) {
        als_passive_stop(ctx, ALS_REASON_STOP);
        return;
    }
    if (ALS_OPENED == 0) return;

    uint32_t value = 0;
    int ok = ALS_FW_READ(&value) == 0;
    if (ok) {
        ALS_VALUE = value;
        ALS_FW_RING_PUSH(value);
        uint32_t peak = ALS_FW_RING_PEAK();
        ALS_PEAK = peak;
        ALS_FW_TARGET(peak);
    }
    ctx->als_read_ok = (uint8_t)ok;
    ALS_STATUS = ALS_STATUS_POLLING;
    ALS_FW_TIMER_START(ctx->als_interval_ms);

    if (!ok) return;
    uint32_t last = ctx->als_last_reported;
    uint32_t diff = value > last ? value - last : last - value;
    int due = ctx->als_last_report_tick == 0 || diff >= ctx->als_min_delta;
    if (!due && ctx->als_heartbeat_ms &&
        (uint32_t)(FW_MS_TICK - ctx->als_last_report_tick) >= ctx->als_heartbeat_ms) due = 1;
    if (due) als_send_report(ctx, ALS_REASON_POLL);
}

static int als_passive_start(customCfwContext *ctx, uint8_t flags, uint32_t interval,
                             uint32_t min_delta, uint32_t heartbeat) {
    if (interval < ALS_INTERVAL_MIN) interval = ALS_INTERVAL_MIN;
    if (interval > ALS_INTERVAL_MAX) interval = ALS_INTERVAL_MAX;
    ctx->als_flags = flags;
    ctx->als_interval_ms = (uint16_t)interval;
    ctx->als_min_delta = (uint16_t)min_delta;
    ctx->als_heartbeat_ms = (uint16_t)heartbeat;

    if (!ctx->als_hooked) {
        volatile uint32_t *fn = als_hub_entry();
        if (fn == 0) return -2;
        uint32_t orig = *fn;
        if (orig != (uint32_t)&als_hub_handler) ctx->als_orig_handler = orig;
        if (ctx->als_orig_handler == 0) return -2;
        *fn = (uint32_t)&als_hub_handler;
        ctx->als_hooked = 1;
    }
    if (ALS_OPENED == 0) {
        int r = ALS_FW_FUNC_OPEN(ALS_HUB_FUNC_ID);
        if (r != 0) {
            als_passive_stop(ctx, ALS_REASON_STOP);
            return r;
        }
        ctx->als_opened_by_cfw = 1;
    }
    als_send_report(ctx, ALS_REASON_START);
    ctx->als_last_report_tick = 0;
    return 0;
}

int als_control(const uint8_t *src, uint32_t srclen) {
    if (srclen < 2) return -1;
    customCfwContext *ctx = getCustomCfwContext();
    if (ctx == 0) return -1;
    // external(Even G2 firmware): the slave lens never opens its light sensor.
    if (ALS_FW_SIDE() != 1) return 0;
    uint8_t op = src[1];
    if (op == 0) {
        als_send_report(ctx, ALS_REASON_QUERY);
        return 0;
    }
    if (op == 1) {
        uint8_t flags = srclen >= 3 ? src[2] : 0;
        uint32_t interval = srclen >= 5 ? ((uint32_t)src[3] | ((uint32_t)src[4] << 8)) : ALS_INTERVAL_DEFAULT;
        uint32_t min_delta = srclen >= 7 ? ((uint32_t)src[5] | ((uint32_t)src[6] << 8)) : 1u;
        uint32_t heartbeat = srclen >= 9 ? ((uint32_t)src[7] | ((uint32_t)src[8] << 8)) : 5000u;
        return als_passive_start(ctx, flags, interval, min_delta, heartbeat);
    }
    if (op == 2) {
        als_passive_stop(ctx, ALS_REASON_STOP);
        return 0;
    }
    return -1;
}

static void als_cleanup_session(void) {
    customCfwContext *ctx = peekCustomCfwContext();
    if (ctx == 0) return;
    if (ctx->als_hooked || ctx->als_opened_by_cfw) als_passive_stop(ctx, ALS_REASON_STOP);
}

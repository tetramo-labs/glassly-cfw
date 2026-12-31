#include "cfw_context.h"
#include "protobuf.h"
#include "scene.h"

typedef int  (*send_fn)(int type, int sid, unsigned char *buf, unsigned len);
typedef int  (*pb_decode_fn)(void *stream, const void *fields, void *dest);

#define MIC_CONTROL_FIELD 103u
void mic_apply_control(const uint8_t *data, uint32_t len);
unsigned mic_append_status(unsigned char *buf, unsigned len, unsigned capacity);
#define ANCS_CONTROL_FIELD 126u
void ancs_apply_control(const uint8_t *data, uint32_t len);
#define KEYBOARD_CONTROL_FIELD 130u
void keyboard_apply_control(const uint8_t *data, uint32_t len);

#define BLE_CONTROL_FIELD 127u
void ble_apply_control(const uint8_t *data, uint32_t len);
unsigned ble_append_status(unsigned char *buf, unsigned len, unsigned capacity);
#define VOLUME_GATE_CONTROL_FIELD 132u
void volume_gate_apply_control(const uint8_t *data, uint32_t len);
unsigned volume_gate_append_status(unsigned char *buf, unsigned len, unsigned capacity);
#define STABILIZER_CONTROL_FIELD 134u
void stabilizer_apply_control(const uint8_t *data, uint32_t len);
#define LENS_PANEL_CONTROL_FIELD 136u
void lens_panel_apply_control(const uint8_t *data, uint32_t len);
typedef void (*display_start_fn)(unsigned app_id, void *arg, unsigned arg_len, void *cb);

#define FW_SEND 0x0047ef05
#define FW_NOTIFY_SEND 0x0047f025u
#define FW_PB_DECODE ((pb_decode_fn)0x0049f1a5u)
#define FW_DISPLAY_START ((display_start_fn)0x0046a673u)
#define FW_SIDE_ID ((lens_side_fn)0x00465d4du)
typedef unsigned (*wear_status_fn)(void);
#define FW_WEAR_STATUS ((wear_status_fn)0x004adddbu)

#define FACECLAW_PROTO_VERSION 1u
#define FACECLAW_CONTROL_FIELD 101u
#define FACECLAW_EVENT_FIELD   102u
#define FACECLAW_OP_ACQUIRE    1u
#define FACECLAW_OP_RELEASE    2u
#define FACECLAW_OP_CLAIM      3u
#define FACECLAW_OP_READY      4u
#define FACECLAW_OP_FB_ACQUIRE 5u
#define FACECLAW_OP_FB_RELEASE 6u
#define FACECLAW_OP_WEAR_QUERY 7u
#define FACECLAW_OP_WAKE_INPUT 8u
#define FACECLAW_OP_IDLE 9u
#define FACECLAW_OP_CLOCK_MODE 10u
#define FACECLAW_OP_LIGHT_OFFSET 11u
#define LIGHT_OFFSET_MAX 50u
static void als_set_offset(customCfwContext *ctx, int offset);
static void als_apply_auto_setting(const uint8_t *buf, uint32_t len, void *decoded);
static unsigned power_append_status(unsigned char *buf, unsigned len, unsigned capacity);
static void wake_input_control(customCfwContext *ctx, int disable);
#define FACECLAW_EVENT_WAKE    1u
#define FACECLAW_EVENT_TAP     2u
#define FACECLAW_EVENT_LONG    3u
#define FACECLAW_EVENT_RELEASE 4u
#define FACECLAW_EVENT_WAKE_HEADUP 5u
#define FACECLAW_FALLBACK_MS   400u
#define FACECLAW_CLAIMED_MS    5000u

static customCfwContext *faceclaw_context_if_valid(void) {
    customCfwContext *ctx = *(customCfwContext **)CFW_CTX_SLOT;
    if (((uintptr_t)ctx & 3u) != 0 ||
        (uintptr_t)ctx - 0x20000000u >= 0x00800000u) return 0;
    return ctx->magic == CFW_CTX_MAGIC && ctx->ctx_size == sizeof(*ctx) ? ctx : 0;
}

__attribute__((used, noinline)) int cfw_wake_lease_active(void) {
    customCfwContext *ctx = faceclaw_context_if_valid();
    if (!ctx || ctx->wake_lease_deadline == 0) return 0;
    if (!cfw_display_lease_live(ctx->wake_lease_deadline, FW_MS_TICK)) {
        ctx->wake_lease_deadline = 0;
        return 0;
    }
    return 1;
}

__attribute__((used, noinline)) int cfw_fb_lease_active(void) {
    customCfwContext *ctx = faceclaw_context_if_valid();
    if (!ctx || ctx->direct_lease_deadline == 0) return 0;
    if (!cfw_display_lease_live(ctx->direct_lease_deadline, FW_MS_TICK)) {
        ctx->direct_lease_deadline = 0;
        ctx->direct_active = 0;
        lens_idle_end(ctx);
        cfw_cache_lose(ctx);
        return 0;
    }
    return 1;
}

static void faceclaw_launch_pending_dashboard(customCfwContext *ctx) {
    if (!ctx || !ctx->wake_dashboard_pending) return;
    ctx->wake_dashboard_pending = 0;
    ctx->wake_nonce = 0;
    if (ctx->wake_fallback_timer) FW_TIMER_STOP(ctx->wake_fallback_timer);
    FW_DISPLAY_START(1, 0, 0, 0);
}

void faceclaw_wake_fallback_tick(void *arg) {
    customCfwContext *ctx = (customCfwContext *)arg;
    if (!ctx || ctx->magic != CFW_CTX_MAGIC) return;
    if (!ctx->wake_dashboard_pending) return;
    ctx->wake_dashboard_pending = 0;
    ctx->wake_nonce = 0;
    FW_DISPLAY_START(1, 0, 0, 0);
}

static int faceclaw_arm_fallback(customCfwContext *ctx, uint32_t delay_ms) {
    if (ctx->wake_fallback_timer == 0) {
        ctx->wake_fallback_timer =
            FW_TIMER_NEW(CFW_FN_ADDR(faceclaw_wake_fallback_tick), 0, ctx, 0);
    }
    if (ctx->wake_fallback_timer == 0) return 0;
    FW_TIMER_STOP(ctx->wake_fallback_timer);
    return FW_TIMER_START(ctx->wake_fallback_timer, delay_ms) == 0;
}

static void faceclaw_send_wake_event(customCfwContext *ctx, unsigned event) {
    if (!ctx || FW_SIDE_ID() != 1) return;
    unsigned char *p = ctx->wake_notify_buf;
    p[0] = 0x08; p[1] = 0x03;
    p[2] = 0x10; p[3] = 0x00;
    p[4] = 0xb2; p[5] = 0x06; p[6] = 0x06;
    p[7] = 'F'; p[8] = 'C';
    p[9] = FACECLAW_PROTO_VERSION;
    p[10] = (unsigned char)event;
    p[11] = (unsigned char)ctx->wake_nonce;
    p[12] = (unsigned char)(ctx->wake_nonce >> 8);
    ((send_fn)FW_SEND)(1, 9, p, 13);
}

static void cfw_scene_notify_settled(customCfwContext *ctx, uint16_t tag) {
    if (!ctx || FW_SIDE_ID() != 1) return;
    unsigned char *p = ctx->scene_notify_buf;
    p[0] = 0x08; p[1] = 0x03;
    p[2] = 0x10; p[3] = 0x00;
    p[4] = 0x8a; p[5] = 0x08; p[6] = 0x02;
    p[7] = (unsigned char)tag;
    p[8] = (unsigned char)(tag >> 8);
    ((send_fn)FW_SEND)(1, 9, p, 9);
}

static void faceclaw_send_gesture_event(customCfwContext *ctx, unsigned event, unsigned source) {
    if (!ctx || FW_SIDE_ID() != 1) return;
    unsigned char *p = ctx->gesture_notify_buf;
    p[0] = 0x08; p[1] = 0x03;
    p[2] = 0x10; p[3] = 0x00;
    p[4] = 0xb2; p[5] = 0x06; p[6] = 0x06;
    p[7] = 'F'; p[8] = 'C';
    p[9] = FACECLAW_PROTO_VERSION;
    p[10] = (unsigned char)event;
    p[11] = (unsigned char)source;
    p[12] = 0;
    ((send_fn)FW_SEND)(1, 9, p, 13);
}

#define IDLE_GESTURE_TAP     0u
#define IDLE_GESTURE_LONG    3u
#define IDLE_GESTURE_RELEASE 0xeu

void faceclaw_idle_input_forward(const unsigned char *record) {
    if (!record) return;
    uint32_t subtype = (uint32_t)record[4] | ((uint32_t)record[5] << 8) |
                       ((uint32_t)record[6] << 16) | ((uint32_t)record[7] << 24);
    unsigned event = subtype == IDLE_GESTURE_TAP ? FACECLAW_EVENT_TAP
                   : subtype == IDLE_GESTURE_LONG ? FACECLAW_EVENT_LONG
                   : subtype == IDLE_GESTURE_RELEASE ? FACECLAW_EVENT_RELEASE : 0u;
    if (event == 0u || !cfw_wake_lease_active()) return;
    faceclaw_send_gesture_event(faceclaw_context_if_valid(), event, record[2]);
}

__attribute__((used, noinline)) void faceclaw_send_wear_event(unsigned wearing) {
    customCfwContext *ctx = getCustomCfwContext();
    if (!ctx) return;
    cfw_stab_wear_changed(ctx);
    unsigned char *p = ctx->wear_notify_buf;
    p[0] = 0x08; p[1] = 0x03;
    p[2] = 0x10; p[3] = 0x00;
    p[4] = 0x2a; p[5] = 0x04;
    p[6] = 0x08; p[7] = 0x01;
    p[8] = 0x10; p[9] = wearing ? 1u : 0u;
    ((send_fn)FW_NOTIFY_SEND)(1, 0x10, p, 10);
}

static void faceclaw_display_start_with(unsigned app_id, void *arg, unsigned arg_len, void *cb,
                                        unsigned event) {
    customCfwContext *ctx = faceclaw_context_if_valid();
    if (app_id != 1 || !cfw_wake_lease_active() || !ctx) {
        FW_DISPLAY_START(app_id, arg, arg_len, cb);
        return;
    }
    if (ctx->wake_dashboard_pending) {
        if (event == FACECLAW_EVENT_WAKE) faceclaw_launch_pending_dashboard(ctx);
        return;
    }
    uint16_t nonce = (uint16_t)(ctx->wake_nonce + 1u);
    if (nonce == 0) nonce = 1;
    ctx->wake_nonce = nonce;
    ctx->wake_dashboard_pending = 1;
    if (!faceclaw_arm_fallback(ctx, FACECLAW_FALLBACK_MS)) {
        faceclaw_launch_pending_dashboard(ctx);
        return;
    }
    faceclaw_send_wake_event(ctx, event);
}

void faceclaw_display_start(unsigned app_id, void *arg, unsigned arg_len, void *cb) {
    faceclaw_display_start_with(app_id, arg, arg_len, cb, FACECLAW_EVENT_WAKE);
}

void faceclaw_display_start_headup(unsigned app_id, void *arg, unsigned arg_len, void *cb) {
    faceclaw_display_start_with(app_id, arg, arg_len, cb, FACECLAW_EVENT_WAKE_HEADUP);
}

static int faceclaw_read_varint(
    const uint8_t **cursor, const uint8_t *end, uint32_t *value
) {
    uint32_t out = 0;
    uint32_t shift = 0;
    const uint8_t *p = *cursor;
    while (p < end && shift < 32) {
        uint8_t byte = *p++;
        out |= (uint32_t)(byte & 0x7fu) << shift;
        if ((byte & 0x80u) == 0) {
            *cursor = p;
            *value = out;
            return 1;
        }
        shift += 7;
    }
    return 0;
}

static void faceclaw_apply_control(const uint8_t *data, uint32_t len) {
    if (len < 6 || data[0] != 'F' || data[1] != 'C' ||
        data[2] != FACECLAW_PROTO_VERSION) return;
    customCfwContext *ctx = getCustomCfwContext();
    if (!ctx) return;
    uint8_t op = data[3];
    uint16_t nonce = (uint16_t)data[4] | ((uint16_t)data[5] << 8);
    if (op == FACECLAW_OP_ACQUIRE) {
        ctx->wake_lease_deadline = FW_MS_TICK + CFW_DISPLAY_LEASE_MS;
    } else if (op == FACECLAW_OP_RELEASE) {
        ctx->wake_lease_deadline = 0;
        faceclaw_launch_pending_dashboard(ctx);
    } else if (op == FACECLAW_OP_CLAIM) {
        if (cfw_wake_lease_active() && ctx->wake_dashboard_pending) {
            ctx->wake_nonce = nonce;
            faceclaw_arm_fallback(ctx, FACECLAW_CLAIMED_MS);
        }
    } else if (op == FACECLAW_OP_READY) {
        if (cfw_wake_lease_active() && ctx->wake_dashboard_pending &&
            ctx->wake_nonce == nonce) {
            ctx->wake_dashboard_pending = 0;
            ctx->wake_nonce = 0;
            if (ctx->wake_fallback_timer) FW_TIMER_STOP(ctx->wake_fallback_timer);
        }
    } else if (op == FACECLAW_OP_FB_ACQUIRE) {
        if (!cfw_display_lease_live(ctx->direct_lease_deadline, FW_MS_TICK)) {
            ctx->direct_active = 0;
            lens_idle_end(ctx);
            cfw_cache_lose(ctx);
        }
        ctx->direct_lease_deadline = FW_MS_TICK + CFW_DISPLAY_LEASE_MS;
    } else if (op == FACECLAW_OP_FB_RELEASE) {
        ctx->direct_lease_deadline = 0;
        ctx->direct_active = 0;
        lens_idle_end(ctx);
        cfw_cache_lose(ctx);
    } else if (op == FACECLAW_OP_WAKE_INPUT && len == 6 && nonce <= 1u) {
        wake_input_control(ctx, nonce);
    } else if (op == FACECLAW_OP_IDLE && len == 6 && nonce <= 3u) {
        ctx->power.options = (uint8_t)nonce;
        ctx->power.deadline = nonce ? FW_MS_TICK + CFW_DISPLAY_LEASE_MS : 0;
    } else if (op == FACECLAW_OP_CLOCK_MODE && len == 6 && nonce <= 1u) {
        cfw_set_clock_mode(nonce);
    } else if (op == FACECLAW_OP_LIGHT_OFFSET && len == 6 && nonce <= 2u * LIGHT_OFFSET_MAX) {
        als_set_offset(ctx, (int)nonce - (int)LIGHT_OFFSET_MAX);
    } else if (op == FACECLAW_OP_WEAR_QUERY) {
        unsigned status = FW_WEAR_STATUS();
        if (status == 1u || status == 2u)
            faceclaw_send_wear_event(status == 2u ? 1u : 0u);
    }
}

static void faceclaw_scan_settings_control(const uint8_t *buf, uint32_t len) {
    const uint8_t *p = buf;
    const uint8_t *end = buf + len;
    while (p < end) {
        uint32_t key;
        if (!faceclaw_read_varint(&p, end, &key)) return;
        uint32_t field = key >> 3;
        uint32_t wire = key & 7u;
        if (wire == 0) {
            uint32_t ignored;
            if (!faceclaw_read_varint(&p, end, &ignored)) return;
        } else if (wire == 1) {
            if ((uint32_t)(end - p) < 8) return;
            p += 8;
        } else if (wire == 2) {
            uint32_t item_len;
            if (!faceclaw_read_varint(&p, end, &item_len) ||
                item_len > (uint32_t)(end - p)) return;
            if (field == FACECLAW_CONTROL_FIELD)
                faceclaw_apply_control(p, item_len);
            else if (field == MIC_CONTROL_FIELD)
                mic_apply_control(p, item_len);
            else if (field == ANCS_CONTROL_FIELD)
                ancs_apply_control(p, item_len);
            else if (field == BLE_CONTROL_FIELD)
                ble_apply_control(p, item_len);
            else if (field == KEYBOARD_CONTROL_FIELD)
                keyboard_apply_control(p, item_len);
            else if (field == VOLUME_GATE_CONTROL_FIELD)
                volume_gate_apply_control(p, item_len);
            else if (field == STABILIZER_CONTROL_FIELD)
                stabilizer_apply_control(p, item_len);
            else if (field == LENS_PANEL_CONTROL_FIELD)
                lens_panel_apply_control(p, item_len);
            p += item_len;
        } else if (wire == 5) {
            if ((uint32_t)(end - p) < 4) return;
            p += 4;
        } else {
            return;
        }
    }
}

int settings_decode_wrapper(void *stream, const void *fields, void *dest) {
    uint32_t *words = (uint32_t *)stream;
    const uint8_t *buf = (const uint8_t *)words[1];
    uint32_t len = words[2];
    if (buf && len) faceclaw_scan_settings_control(buf, len);
    int decoded = FW_PB_DECODE(stream, fields, dest);
    if (decoded && buf && len) als_apply_auto_setting(buf, len, dest);
    return decoded;
}

__attribute__((naked)) void faceclaw_evenai_display_entry(void) {
    __asm volatile(
        "push {r0-r6, lr}\n"
        "mov r6, r0\n"
        "cmp r0, #0\n"
        "bne 1f\n"
        "bl cfw_wake_lease_active\n"
        "cmp r0, #0\n"
        "bne 2f\n"
        "ldmia sp, {r0-r3}\n"
        "mov r6, r0\n"
        "1:\n"
        "movw r12, #0x919b\n"
        "movt r12, #0x004f\n"
        "bx r12\n"
        "2:\n"
        "pop {r0-r6, pc}\n"
    );
}

#define SETTINGS_RESPONSE_CAPACITY 256u

#define G2_CHARGER_CACHE ((const volatile int32_t *)0x20076c2cu)
static unsigned diag_append_status(unsigned char *buf, unsigned len, unsigned capacity) {
    customCfwContext *ctx = faceclaw_context_if_valid();
    unsigned char d[24] = {1};
    int32_t soc = G2_CHARGER_CACHE[1];
    int32_t mv = G2_CHARGER_CACHE[2];
    int32_t ma = G2_CHARGER_CACHE[3];
    unsigned side = FW_SIDE_ID();
    if ((side == 1 || side == 2) && soc >= 0 && soc <= 100 &&
        mv >= 2000 && mv <= 5000 && ma >= -1000 && ma <= 1000) {
        d[9] = (unsigned char)(0xd0u | side);
        d[10] = (unsigned char)soc;
        d[11] = (unsigned char)mv; d[12] = (unsigned char)(mv >> 8);
        d[13] = (unsigned char)ma; d[14] = (unsigned char)((uint16_t)ma >> 8);
    }
    if (!ctx && !d[9]) return len;
    if (ctx) {
        uint32_t gt = ctx->gate_timeouts > 0xffffu ? 0xffffu : ctx->gate_timeouts;
        uint32_t af = ctx->alloc_fail_count > 0xffffu ? 0xffffu : ctx->alloc_fail_count;
        uint32_t wu = ctx->last_worker_us / 100u;
        if (wu > 0xffffu) wu = 0xffffu;
        d[1] = (unsigned char)ctx->nack_count; d[2] = (unsigned char)(ctx->nack_count >> 8);
        d[3] = ctx->nack_reason;
        d[4] = ctx->worker_fail_mode;
        d[5] = (unsigned char)ctx->worker_fail_count; d[6] = (unsigned char)(ctx->worker_fail_count >> 8);
        d[7] = (unsigned char)gt; d[8] = (unsigned char)(gt >> 8);
        d[23] = (uint8_t)((ctx->wake_input_deadline ? 1u : 0u) |
                          (ctx->wake_input_closed ? 2u : 0u) | ctx->mic_open_flags);
        d[15] = ctx->direct_pending;
        d[16] = ctx->direct_active;
        d[17] = ctx->gate_held;
        d[18] = (unsigned char)af; d[19] = (unsigned char)(af >> 8);
        d[20] = ctx->alloc_fail_heap;
        d[21] = (unsigned char)wu; d[22] = (unsigned char)(wu >> 8);
    }
    return pb_append_bytes_field(buf, len, capacity, 107u, d, (unsigned)sizeof(d));
}

int settings_send_wrapper(int type, int sid, unsigned char *buf, unsigned len) {
    if (sid == 9) {
        static const char caps[] = "GLASSLYCFW/79";
        len = pb_append_bytes_field(buf, len, SETTINGS_RESPONSE_CAPACITY,
                                    100u, (const unsigned char *)caps,
                                    (unsigned)sizeof(caps) - 1u);
        len = diag_append_status(buf, len, SETTINGS_RESPONSE_CAPACITY);
        len = mic_append_status(buf, len, SETTINGS_RESPONSE_CAPACITY);
        len = ble_append_status(buf, len, SETTINGS_RESPONSE_CAPACITY);
        len = volume_gate_append_status(buf, len, SETTINGS_RESPONSE_CAPACITY);
        len = power_append_status(buf, len, 230u);
        int result = ((send_fn)FW_SEND)(type, sid, buf, len);
        if (result == 0) {
            const uint8_t query[2] = {17, 0};
            ring_battery_control(query, sizeof(query));
        }
        return result;
    }
    return ((send_fn)FW_SEND)(type, sid, buf, len);
}

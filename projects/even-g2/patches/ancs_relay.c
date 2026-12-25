#include <stdint.h>
#include "cfw_context.h"
#include "malloc.h"

#define ANCS_PROTO_VERSION 1u
#define ANCS_RELAY_FIELD   125u

#define ANCS_OP_ENABLE   1u
#define ANCS_OP_DISABLE  2u
#define ANCS_OP_QUERY    3u
#define ANCS_OP_ACTION   4u
#define ANCS_OP_RENEW    5u

#define ANCS_KIND_SOURCE 1u
#define ANCS_KIND_ATTR   2u
#define ANCS_KIND_APP    3u
#define ANCS_KIND_STATUS 4u

#define ANCS_LEASE_MS    90000u
#define ANCS_RING_BYTES  4096u
#define ANCS_RING_MASK   (ANCS_RING_BYTES - 1u)
#define ANCS_MSG_MAX     150u
#define ANCS_HDR_LEN     4u
#define ANCS_ATTR_FIXED  (ANCS_HDR_LEN + 9u)
#define ANCS_APP_FIXED   (ANCS_HDR_LEN + 5u)
#define ANCS_APP_ID_MAX  64u
#define ANCS_TICK_MS     20u
#define ANCS_RETRY_MS    100u
#define ANCS_BURST       2u

#define ANCC_CB_CONN_ID        0x000u
#define ANCC_CB_HDL_LIST       0x004u
#define ANCC_CB_ACTIVE         0x008u
#define ANCC_CB_BUF_INDEX      0x00cu
#define ANCC_CB_ATTR_BUF       0x35cu
#define ANCC_ACTIVE_PARSE_IDX  0x006u
#define ANCC_ACTIVE_ATTR_LEN   0x008u
#define ANCC_ACTIVE_ATTR_ID    0x00au
#define ANCC_ACTIVE_UID        0x010u
#define ANCC_ACTIVE_ATTR_BUF   0x354u
#define ANCC_ATTR_BUF_BYTES    0x400u
#define ANCC_NOTIF_BYTES       8u

typedef int  (*ancs_push_fn)(uint8_t *notif);
typedef void (*ancs_notif_fn)(uint8_t *notif);
typedef void (*ancs_attr_fn)(uint8_t *active);
typedef int  (*ancs_parse_fn)(void);
typedef void (*ancs_perform_fn)(uint16_t *hdl_list, uint32_t uid, uint32_t action);

#ifndef ANCS_HOST_TEST
#define FW_ANCC_LIST_PUSH ((ancs_push_fn)0x004d7753u)
#define FW_ANCC_REMOVE_CB ((ancs_notif_fn)0x004d793du)
#define FW_ANCC_ATTR_CB   ((ancs_attr_fn)0x004d8335u)
#define FW_ANCC_PARSE_APP ((ancs_parse_fn)0x004d8531u)
#define FW_ANCC_PERFORM   ((ancs_perform_fn)0x004d7661u)
#define ANCS_CB           ((volatile uint8_t *)0x20065cf0u)
#define ANCS_SEND(buf, len)   ((send_fn)FW_SEND)(1, 9, (buf), (len))
#define ANCS_NOW()            FW_MS_TICK
#define ANCS_SIDE()           FW_SIDE_ID()
#define ANCS_CTX()            getCustomCfwContext()
#define ANCS_PEEK()           peekCustomCfwContext()
#define ANCS_ALLOC(n)         cfw_malloc(n)
#define ANCS_TIMER_NEW(cb, arg) FW_TIMER_NEW((void *)(cb), 0, (arg), 0)
#define ANCS_TIMER_START(t, ms) FW_TIMER_START((t), (ms))
#define ANCS_TIMER_STOP(t)      FW_TIMER_STOP(t)
#define ANCS_TIMER_DELETE(t)    FW_TIMER_DELETE(t)
#endif

void ancs_relay_tick(void *arg);

static int ancs_lease_live(const customCfwContext *ctx) {
    return ctx->ancs_lease_deadline != 0 &&
           (int32_t)(ctx->ancs_lease_deadline - ANCS_NOW()) > 0;
}

static int ancs_relay_armed(const customCfwContext *ctx) {
    return ctx->ancs_ring != 0 && ancs_lease_live(ctx);
}

static void ancs_kick(customCfwContext *ctx) {
    if (!ctx->ancs_idle || ctx->ancs_timer == 0) return;
    ctx->ancs_idle = 0;
    if (ANCS_TIMER_START(ctx->ancs_timer, ANCS_TICK_MS) != 0) ctx->ancs_idle = 1;
}

static int ancs_push(customCfwContext *ctx, const uint8_t *hdr, uint32_t hdr_len,
                     const uint8_t *body, uint32_t body_len) {
    uint32_t len = hdr_len + body_len;
    uint32_t used = (uint16_t)(ctx->ancs_head - ctx->ancs_tail);
    if (len > ANCS_MSG_MAX || ANCS_RING_BYTES - used < len + 2u) {
        ctx->ancs_drops++;
        return 0;
    }
    uint8_t *ring = ctx->ancs_ring;
    uint32_t w = ctx->ancs_head;
    ring[w++ & ANCS_RING_MASK] = (uint8_t)len;
    ring[w++ & ANCS_RING_MASK] = ctx->ancs_epoch;
    for (uint32_t i = 0; i < hdr_len; i++) ring[w++ & ANCS_RING_MASK] = hdr[i];
    for (uint32_t i = 0; i < body_len; i++) ring[w++ & ANCS_RING_MASK] = body[i];
    ctx->ancs_head = (uint16_t)w;
    ancs_kick(ctx);
    return 1;
}

static void ancs_relay_source(const uint8_t *notif) {
    customCfwContext *ctx = ANCS_PEEK();
    if (!ctx || !notif || !ancs_relay_armed(ctx)) return;
    uint8_t hdr[ANCS_HDR_LEN] = { 'A', 'N', ANCS_PROTO_VERSION, ANCS_KIND_SOURCE };
    ancs_push(ctx, hdr, sizeof hdr, notif, ANCC_NOTIF_BYTES);
}

static void ancs_relay_attr(const uint8_t *active) {
    customCfwContext *ctx = ANCS_PEEK();
    if (!ctx || !active || !ancs_relay_armed(ctx)) return;
    uint32_t parse = rd16(active + ANCC_ACTIVE_PARSE_IDX);
    uint32_t total = rd16(active + ANCC_ACTIVE_ATTR_LEN);
    if (parse > ANCC_ATTR_BUF_BYTES || total > ANCC_ATTR_BUF_BYTES - parse) return;
    const uint8_t *data = active + ANCC_ACTIVE_ATTR_BUF + parse;
    uint8_t hdr[ANCS_ATTR_FIXED] = { 'A', 'N', ANCS_PROTO_VERSION, ANCS_KIND_ATTR };
    for (uint32_t i = 0; i < 4; i++) hdr[4 + i] = active[ANCC_ACTIVE_UID + i];
    hdr[8] = active[ANCC_ACTIVE_ATTR_ID];
    hdr[9] = (uint8_t)total;
    hdr[10] = (uint8_t)(total >> 8);
    uint32_t off = 0;
    do {
        uint32_t chunk = total - off;
        if (chunk > ANCS_MSG_MAX - ANCS_ATTR_FIXED) chunk = ANCS_MSG_MAX - ANCS_ATTR_FIXED;
        hdr[11] = (uint8_t)off;
        hdr[12] = (uint8_t)(off >> 8);
        if (!ancs_push(ctx, hdr, sizeof hdr, data + off, chunk)) return;
        off += chunk;
    } while (off < total);
}

static void ancs_relay_app(void) {
    customCfwContext *ctx = ANCS_PEEK();
    if (!ctx || !ancs_relay_armed(ctx)) return;
    const uint8_t *buf = (const uint8_t *)ANCS_CB + ANCC_CB_ATTR_BUF;
    uint32_t n = rd16((const uint8_t *)ANCS_CB + ANCC_CB_BUF_INDEX);
    if (n > ANCC_ATTR_BUF_BYTES) n = ANCC_ATTR_BUF_BYTES;
    if (n < 5 || buf[0] != 1) return;
    uint32_t idx = 1;
    while (idx < n && buf[idx] != 0) idx++;
    uint32_t id_len = idx - 1;
    if (idx + 4 > n || buf[idx + 1] != 0 || id_len > ANCS_APP_ID_MAX) return;
    uint32_t total = rd16(buf + idx + 2);
    if (total > n - (idx + 4)) return;
    const uint8_t *data = buf + idx + 4;
    uint8_t hdr[ANCS_APP_FIXED + ANCS_APP_ID_MAX];
    hdr[0] = 'A'; hdr[1] = 'N'; hdr[2] = ANCS_PROTO_VERSION; hdr[3] = ANCS_KIND_APP;
    hdr[4] = (uint8_t)total;
    hdr[5] = (uint8_t)(total >> 8);
    hdr[8] = (uint8_t)id_len;
    for (uint32_t i = 0; i < id_len; i++) hdr[ANCS_APP_FIXED + i] = buf[1 + i];
    uint32_t hdr_len = ANCS_APP_FIXED + id_len;
    uint32_t off = 0;
    do {
        uint32_t chunk = total - off;
        if (chunk > ANCS_MSG_MAX - hdr_len) chunk = ANCS_MSG_MAX - hdr_len;
        hdr[6] = (uint8_t)off;
        hdr[7] = (uint8_t)(off >> 8);
        if (!ancs_push(ctx, hdr, hdr_len, data + off, chunk)) return;
        off += chunk;
    } while (off < total);
}

__attribute__((used, noinline)) int ancs_hook_source(uint8_t *notif) {
    ancs_relay_source(notif);
    return FW_ANCC_LIST_PUSH(notif);
}

__attribute__((used, noinline)) void ancs_hook_remove(uint8_t *notif) {
    ancs_relay_source(notif);
    FW_ANCC_REMOVE_CB(notif);
}

__attribute__((used, noinline)) void ancs_hook_attr(uint8_t *active) {
    ancs_relay_attr(active);
    FW_ANCC_ATTR_CB(active);
}

__attribute__((used, noinline)) int ancs_hook_app(void) {
    ancs_relay_app();
    return FW_ANCC_PARSE_APP();
}

static uint32_t ancs_frame_len(uint32_t body_len) { return body_len >= 0x80u ? 8u : 7u; }

static void ancs_frame_notify(uint8_t *p, uint32_t body_len) {
    p[0] = 0x08; p[1] = 0x03;
    p[2] = 0x10; p[3] = 0x00;
    p[4] = 0xEA; p[5] = 0x07;
    if (body_len >= 0x80u) { p[6] = (uint8_t)(0x80u | (body_len & 0x7fu)); p[7] = (uint8_t)(body_len >> 7); }
    else p[6] = (uint8_t)body_len;
}

void ancs_relay_tick(void *arg) {
    customCfwContext *ctx = (customCfwContext *)arg;
    if (!ctx || ctx->magic != CFW_CTX_MAGIC || !ctx->ancs_ring) return;
    uint8_t *ring = ctx->ancs_ring;
    if (!ancs_lease_live(ctx)) {
        ctx->ancs_lease_deadline = 0;
        ctx->ancs_tail = ctx->ancs_head;
        ctx->ancs_idle = 1;
        return;
    }
    uint32_t sent = 0;
    int failed = 0;
    while (sent < ANCS_BURST && !failed) {
        uint32_t r = ctx->ancs_tail;
        uint32_t used = (uint16_t)(ctx->ancs_head - r);
        if (used == 0) break;
        uint32_t len = ring[r & ANCS_RING_MASK];
        if (len == 0 || len > ANCS_MSG_MAX || used < len + 2u) {
            ctx->ancs_tail = ctx->ancs_head;
            break;
        }
        uint8_t epoch = ring[(r + 1u) & ANCS_RING_MASK];
        uint8_t *p = ctx->ancs_notify_buf;
        uint32_t hdr = ancs_frame_len(len);
        for (uint32_t i = 0; i < len; i++) p[hdr + i] = ring[(r + 2u + i) & ANCS_RING_MASK];
        ctx->ancs_tail = (uint16_t)(r + 2u + len);
        if (epoch != ctx->ancs_epoch) continue;
        ancs_frame_notify(p, len);
        if (ANCS_SEND(p, hdr + len) != 0) {
            if (ctx->ancs_send_errs != 0xffu) ctx->ancs_send_errs++;
            failed = 1;
        } else {
            ctx->ancs_seq++;
        }
        sent++;
    }
    if ((uint16_t)(ctx->ancs_head - ctx->ancs_tail) != 0) {
        ANCS_TIMER_START(ctx->ancs_timer, failed ? ANCS_RETRY_MS : ANCS_TICK_MS);
        return;
    }
    ctx->ancs_idle = 1;
    if ((uint16_t)(ctx->ancs_head - ctx->ancs_tail) != 0) ancs_kick(ctx);
}

static void ancs_send_status(customCfwContext *ctx) {
    uint8_t *p = ctx->ancs_status_buf;
    ancs_frame_notify(p, ANCS_HDR_LEN + 7u);
    p[7] = 'A'; p[8] = 'N'; p[9] = ANCS_PROTO_VERSION; p[10] = ANCS_KIND_STATUS;
    p[11] = ancs_lease_live(ctx) ? 1u : 0u;
    p[12] = (uint8_t)ANCS_SIDE();
    p[13] = (uint8_t)ctx->ancs_drops;
    p[14] = (uint8_t)(ctx->ancs_drops >> 8);
    p[15] = (uint8_t)ctx->ancs_seq;
    p[16] = (uint8_t)(ctx->ancs_seq >> 8);
    p[17] = ctx->ancs_send_errs;
    ANCS_SEND(p, 18);
}

static int ancs_arm(customCfwContext *ctx) {
    if (ctx->ancs_ring == 0) {
        ctx->ancs_ring = (uint8_t *)ANCS_ALLOC(ANCS_RING_BYTES);
        if (ctx->ancs_ring == 0) return 0;
        ctx->ancs_head = 0;
        ctx->ancs_tail = 0;
    }
    if (ctx->ancs_timer == 0) {
        ctx->ancs_timer = ANCS_TIMER_NEW(&ancs_relay_tick, ctx);
        if (ctx->ancs_timer == 0) return 0;
        ctx->ancs_idle = 1;
    }
    return 1;
}

static void ancs_perform_action(uint32_t uid, uint32_t action) {
    if (action > 1u) return;
    if (ANCS_CB[ANCC_CB_CONN_ID] == 0) return;
    uint32_t hdl = rd32((const uint8_t *)ANCS_CB + ANCC_CB_HDL_LIST);
    if ((hdl & 1u) != 0 || hdl - 0x20000000u >= 0x00800000u) return;
    FW_ANCC_PERFORM((uint16_t *)(uintptr_t)hdl, uid, action);
}

void ancs_apply_control(const uint8_t *data, uint32_t len) {
    if (len < 4u || data[0] != 'A' || data[1] != 'N' ||
        data[2] != ANCS_PROTO_VERSION) return;
    if (ANCS_SIDE() != 1u) return;
    customCfwContext *ctx = ANCS_CTX();
    if (!ctx) return;
    uint8_t op = data[3];
    if (op == ANCS_OP_ENABLE) {
        int fresh = !ancs_lease_live(ctx);
        if (ancs_arm(ctx)) {
            if (fresh) ctx->ancs_epoch++;
            ctx->ancs_lease_deadline = ANCS_NOW() + ANCS_LEASE_MS;
            ancs_kick(ctx);
        }
        ancs_send_status(ctx);
    } else if (op == ANCS_OP_DISABLE) {
        ctx->ancs_lease_deadline = 0;
        ancs_kick(ctx);
        ancs_send_status(ctx);
    } else if (op == ANCS_OP_QUERY) {
        ancs_send_status(ctx);
    } else if (op == ANCS_OP_ACTION) {
        if (len >= 9u) ancs_perform_action(rd32(data + 4), data[8]);
    } else if (op == ANCS_OP_RENEW) {
        if (ancs_lease_live(ctx)) ctx->ancs_lease_deadline = ANCS_NOW() + ANCS_LEASE_MS;
    }
}

static void ancs_cleanup_session(void) {
    customCfwContext *ctx = ANCS_PEEK();
    if (!ctx) return;
    ctx->ancs_lease_deadline = 0;
    if (ctx->ancs_timer) {
        ANCS_TIMER_STOP(ctx->ancs_timer);
        if (ANCS_TIMER_DELETE(ctx->ancs_timer) == 0) ctx->ancs_timer = 0;
    }
    ctx->ancs_idle = 1;
}

#include <stdint.h>
#include "cfw_context.h"

#ifndef BLE_LINK_HOST_TEST
#define BLE_PROFILE_SLOT        (*(volatile const uint8_t **)0x20077630u)
#define BLE_STOCK_FAST_PROFILE  ((const uint8_t *)0x007bcb9cu)
#define BLE_STOCK_SLOW_PROFILE  ((const uint8_t *)0x007bcb8cu)
#define BLE_APPLIED_MODE        (*(volatile uint8_t *)0x2000550fu)
#define BLE_WANTED_MODE         (*(volatile uint8_t *)0x2000550du)
#define BLE_SET_WANTED(mode)    (((void (*)(uint32_t))0x0047b52fu)(mode))
#define BLE_DEFER_CANCEL(fn)    (((void (*)(uint32_t))0x00458d87u)(fn))
#define BLE_DEFER_POST(fn, arg, ms) \
    (((void (*)(uint32_t, uint32_t, uint32_t))0x00458be7u)((fn), (arg), (ms)))
#define BLE_REQUEST_CB          0x0047c451u
#define BLE_SEND_REQUEST(mode, conn) (((int (*)(uint32_t, void *))0x0047b5c1u)((mode), (conn)))
#define BLE_CLASSIFY(conn)      (((uint32_t (*)(const void *))0x0047b891u)(conn))
#define BLE_REQ_GEN()           (*(volatile uint16_t *)0x2007835cu)
#define BLE_CONN()              (*(const uint8_t *volatile *)0x200775f8u)
#define BLE_SIDE()              (((uint32_t (*)(void))0x00465d4du)())
#define BLE_PEEK()              peekCustomCfwContext()
#define BLE_CTX()               getCustomCfwContext()
#endif

#define BLE_MODE_FAST      0xa3u
#define BLE_MODE_SLOW      0xa4u
#define BLE_FAST_INTERVAL  6u
#define BLE_PROTO_VERSION  1u
#define BLE_OP_BALANCED    0u
#define BLE_OP_FAST        1u
#define BLE_OP_QUERY       2u
#define BLE_OP_SAVER       3u
#define BLE_CONN_INTERVAL  0x18u
#define BLE_CONN_LATENCY   0x1au

static void ble_write16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static uint32_t ble_read16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static int ble_session_live(const customCfwContext *ctx) {
    return ctx->direct_active && cfw_display_lease_live(ctx->direct_lease_deadline, FW_MS_TICK);
}

#define BLE_COLD __attribute__((noinline, minsize))

BLE_COLD static int ble_holds_fast(const customCfwContext *ctx) {
    return ctx->ble_fast || (!ctx->ble_saver && ble_session_live(ctx));
}

__attribute__((used, noinline)) uint32_t ble_filter_mode(uint32_t mode) {
    customCfwContext *ctx = BLE_PEEK();
    if (ctx && ble_holds_fast(ctx)) return BLE_MODE_FAST;
    return mode;
}

// external(Even G2 firmware): the classifier calls any link under 31.25 ms fast, so 7.5 ms would never be requested.
__attribute__((used, noinline)) uint32_t ble_hook_classify(const uint8_t *conn) {
    customCfwContext *ctx = BLE_PEEK();
    if (ctx && ctx->ble_fast) {
        if (conn && ble_read16(conn + BLE_CONN_INTERVAL) == BLE_FAST_INTERVAL &&
            ble_read16(conn + BLE_CONN_LATENCY) == 0)
            return BLE_MODE_FAST;
        return BLE_MODE_SLOW;
    }
    if (ctx && conn && ble_read16(conn + BLE_CONN_INTERVAL) == BLE_FAST_INTERVAL) return BLE_MODE_SLOW;
    return BLE_CLASSIFY(conn);
}

__attribute__((used, noinline, minsize)) int ble_hook_request(uint32_t mode, void *conn) {
    customCfwContext *ctx = BLE_PEEK();
    int fast = (mode & 0xffu) == BLE_MODE_FAST;
    if (ctx && (fast ? ctx->ble_fast : ctx->ble_saver)) {
        uint8_t *p = fast ? ctx->ble_fast_profile : ctx->ble_slow_profile;
        const uint8_t *stock = fast ? BLE_STOCK_FAST_PROFILE : BLE_STOCK_SLOW_PROFILE;
        for (uint32_t i = 0; i < sizeof(ctx->ble_fast_profile); i++) p[i] = stock[i];
        if (fast) {
            ble_write16(p + 4, BLE_FAST_INTERVAL);
            ble_write16(p + 6, BLE_FAST_INTERVAL);
        }
        ble_write16(p + 8, 0);
        BLE_PROFILE_SLOT = p;
    }
    return BLE_SEND_REQUEST(mode, conn);
}

#ifndef BLE_LINK_HOST_TEST
__attribute__((naked)) void ble_hook_mode(void) {
    __asm volatile(
        "push {r1-r3, lr}\n"
        "mov r0, r5\n"
        "bl ble_filter_mode\n"
        "mov r5, r0\n"
        "pop {r1-r3, lr}\n"
        "movw r12, #0x5401\n"
        "movt r12, #0x0047\n"
        "bx r12\n"
    );
}
#endif

BLE_COLD static void ble_request(uint32_t mode) {
    BLE_APPLIED_MODE = 0;
    BLE_SET_WANTED(mode);
    BLE_DEFER_CANCEL(BLE_REQUEST_CB);
    BLE_DEFER_POST(BLE_REQUEST_CB, mode | ((uint32_t)BLE_REQ_GEN() << 8), 0);
}

static uint8_t ble_mode(const customCfwContext *ctx) {
    return ctx->ble_fast ? BLE_OP_FAST : ctx->ble_saver ? BLE_OP_SAVER : BLE_OP_BALANCED;
}

BLE_COLD static void ble_set_mode(customCfwContext *ctx, uint8_t mode) {
    uint8_t before = ble_mode(ctx);
    if (mode == before) return;
    ctx->ble_fast = mode == BLE_OP_FAST;
    ctx->ble_saver = mode == BLE_OP_SAVER;
    if (BLE_PROFILE_SLOT == ctx->ble_fast_profile) BLE_PROFILE_SLOT = BLE_STOCK_FAST_PROFILE;
    if (BLE_PROFILE_SLOT == ctx->ble_slow_profile) BLE_PROFILE_SLOT = BLE_STOCK_SLOW_PROFILE;
    if (mode != BLE_OP_FAST && before != BLE_OP_FAST && BLE_WANTED_MODE != BLE_MODE_SLOW) return;
    ble_request(ble_holds_fast(ctx) || BLE_WANTED_MODE == BLE_MODE_FAST ? BLE_MODE_FAST : BLE_MODE_SLOW);
}

BLE_COLD void ble_apply_control(const uint8_t *data, uint32_t len) {
    if (len < 4u || data[0] != 'B' || data[1] != 'L' || data[2] != BLE_PROTO_VERSION) return;
    uint8_t op = data[3];
    if (op == BLE_OP_QUERY) return;
    if (op > BLE_OP_SAVER) return;
    customCfwContext *ctx = BLE_CTX();
    if (ctx) ble_set_mode(ctx, op);
}

unsigned ble_append_status(unsigned char *buf, unsigned len, unsigned capacity) {
    customCfwContext *ctx = BLE_PEEK();
    uint8_t body[17] = {'B', 'L', BLE_PROTO_VERSION, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    body[3] = ctx ? ble_mode(ctx) : BLE_OP_BALANCED;
    body[4] = (uint8_t)BLE_SIDE();
    body[5] = BLE_WANTED_MODE;
    body[6] = BLE_APPLIED_MODE;
    const uint8_t *profile = BLE_PROFILE_SLOT;
    if (profile) {
        ble_write16(body + 7, ble_read16(profile + 4));
        ble_write16(body + 9, ble_read16(profile + 6));
        ble_write16(body + 11, ble_read16(profile + 8));
    }
    const uint8_t *conn = BLE_CONN();
    if (conn) {
        ble_write16(body + 13, ble_read16(conn + BLE_CONN_INTERVAL));
        ble_write16(body + 15, ble_read16(conn + BLE_CONN_LATENCY));
    }
    return pb_append_bytes_field(buf, len, capacity, 128u, body, sizeof(body));
}

BLE_COLD static int ble_phone_linked(void) {
    const uint8_t *conn = BLE_CONN();
    return conn != 0 && ble_read16(conn + BLE_CONN_INTERVAL) != 0;
}

static void ble_cleanup_session(void) {
    customCfwContext *ctx = BLE_PEEK();
    if (ctx) ble_set_mode(ctx, BLE_OP_BALANCED);
}

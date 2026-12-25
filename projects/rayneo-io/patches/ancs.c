#include "cfw.h"

#define ANCS_HDR   6u
#define ANCS_CHUNK (UPLINK_MAX - ANCS_HDR)
#define ANCS_MAX_JSON 4096u

static uint32_t cfw_uplink_free(const customCfwContext *ctx) {
    return (uint32_t)((ctx->uplink_head + UPLINK_QUEUE - ctx->uplink_tail - 1u) % UPLINK_QUEUE);
}

static void cfw_ancs_relay(customCfwContext *ctx, const uint8_t *json, uint32_t n) {
    uint32_t chunks = (n + ANCS_CHUNK - 1u) / ANCS_CHUNK;
    if (chunks > cfw_uplink_free(ctx)) cfw_uplink_flush(ctx);
    if (n == 0 || n > ANCS_MAX_JSON || chunks > cfw_uplink_free(ctx)) {
        if (ctx->ancs_drops != 255u) ctx->ancs_drops++;
        return;
    }
    uint8_t seq = ++ctx->ancs_seq;
    uint8_t b[UPLINK_MAX];
    for (uint32_t off = 0; off < n; off += ANCS_CHUNK) {
        uint32_t len = n - off < ANCS_CHUNK ? n - off : ANCS_CHUNK;
        b[0] = RPL_ANCS;
        b[1] = seq;
        cfw_put16(b + 2, (uint16_t)n);
        cfw_put16(b + 4, (uint16_t)off);
        memcpy(b + ANCS_HDR, json + off, len);
        cfw_uplink_push(ctx, b, (uint8_t)(ANCS_HDR + len));
    }
}

__attribute__((used)) void cfw_ancs_hook(void *self, const TIONativeMessage *m) {
    customCfwContext *ctx = cfw_ctx_peek();
    if (ctx && ctx->queried && m && m->data && m->bytes) {
        uint32_t n = m->bytes;
        while (n && m->data[n - 1] == 0) n--;
        cfw_ancs_relay(ctx, m->data, n);
    }
    FW(void (*)(void *, const TIONativeMessage *), FWA_ancs_notification_handler)(self, m);
}

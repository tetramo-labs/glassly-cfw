#include "cfw.h"

int cfw_gesture(customCfwContext *ctx, uint8_t type, uint8_t source) {
    if (!ctx->page_open && !ctx->queried) return 0;
    if ((uint8_t)((ctx->uplink_head + UPLINK_QUEUE - ctx->uplink_tail - 1u) % UPLINK_QUEUE) < 3u) return 0;
    uint8_t b[7];
    b[0] = RPL_GESTURE;
    b[1] = type;
    b[2] = source;
    uint32_t t = fw_tick();
    b[3] = (uint8_t)t; b[4] = (uint8_t)(t >> 8);
    b[5] = (uint8_t)(t >> 16); b[6] = (uint8_t)(t >> 24);
    return cfw_uplink_push(ctx, b, sizeof(b));
}

#define BTN_CFW_NAME "glassly"

static void keyq_push(customCfwContext *ctx, int event) {
    uint8_t w = ctx->keyq_w, n = (uint8_t)((w + 1u) % KEYQ_SIZE);
    if (n != ctx->keyq_r) { ctx->keyq[w] = (uint8_t)event; ctx->keyq_w = n; }
}

static int cfw_btn_interceptor(int event) {
    customCfwContext *ctx = cfw_ctx_peek();
    if (!ctx || !ctx->page_open) return 0;
    switch (event) {
    case BTN_EV_CLICK:
    case BTN_EV_DOUBLE_CLICK:
    case BTN_EV_HOLD_1S:
        keyq_push(ctx, event);
        return 1;
    default:
        return 0;
    }
}

void cfw_input_btn_listen(customCfwContext *ctx) {
    if (ctx->btn_hooked) return;
    ctx->btn_hooked = 1;
    fw_btn_register(BTN_CFW_NAME, (void *)cfw_btn_interceptor);
    cfw_btn_node *h = *(cfw_btn_node *volatile *)BTN_LIST_HEAD;
    if (!h || !h->next) return;
    cfw_btn_node *p = h, *t = h->next;
    while (t->next) { p = t; t = t->next; }
    if (t->cb != cfw_btn_interceptor) return;
    if (p == h) return;
    p->next = 0;
    t->next = h->next;
    h->next = t;
}

void cfw_input_poll(customCfwContext *ctx) {
    while (ctx->keyq_r != ctx->keyq_w) {
        uint8_t event = ctx->keyq[ctx->keyq_r];
        ctx->keyq_r = (uint8_t)((ctx->keyq_r + 1u) % KEYQ_SIZE);
        switch (event) {
        case BTN_EV_CLICK:        cfw_gesture(ctx, GEST_SINGLE, event); break;
        case BTN_EV_DOUBLE_CLICK: cfw_gesture(ctx, GEST_DOUBLE, event); break;
        case BTN_EV_HOLD_1S:      cfw_gesture(ctx, GEST_TAP_HOLD, event); break;
        default: break;
        }
    }
}

#define WHEEL_MAX_DELTA     (CROWN_PER_DETENT * 50)
#define WHEEL_MAX_PER_CALL  8

static int32_t crown_step(const customCfwContext *ctx) {
    return ctx->crown_step ? ctx->crown_step : CROWN_PER_DETENT;
}

void cfw_input_crown_step(customCfwContext *ctx, uint8_t arg) {
    int32_t step = arg * CROWN_ARG_UNITS;
    if (arg && step < CROWN_STEP_MIN) step = CROWN_STEP_MIN;
    ctx->crown_step = (uint16_t)step;
    ctx->crown_accum = 0;
}

static void cfw_wheel_cb(int32_t delta, void *user) {
    customCfwContext *ctx = cfw_ctx_peek();
    (void)user;
    if (!ctx || !ctx->page_open || !delta) return;
    if (delta > WHEEL_MAX_DELTA || delta < -WHEEL_MAX_DELTA) return;
    int32_t step = crown_step(ctx);
    ctx->crown_accum += delta;
    for (int sent = 0; sent < WHEEL_MAX_PER_CALL; sent++) {
        int up = ctx->crown_accum >= step;
        if (!up && ctx->crown_accum > -step) break;
        if (!cfw_gesture(ctx, up ? GEST_SWIPE_UP : GEST_SWIPE_DOWN, 0)) break;
        ctx->crown_accum += up ? -step : step;
    }
    if (ctx->crown_accum > step * 2) ctx->crown_accum = step * 2;
    if (ctx->crown_accum < -step * 2) ctx->crown_accum = -step * 2;
}

void cfw_input_wheel_listen(customCfwContext *ctx, int on) {
    void *monitor = fw_input_monitor();
    if (!monitor) return;
    if (on && !ctx->wheel_listening) {
        if (fw_wheel_register(monitor, (void *)cfw_wheel_cb, ctx)) ctx->wheel_listening = 1;
    } else if (!on && ctx->wheel_listening) {
        fw_wheel_unregister(monitor, (void *)cfw_wheel_cb, ctx);
        ctx->wheel_listening = 0;
    }
}

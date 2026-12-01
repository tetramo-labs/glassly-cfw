/* Head events arrive on the launcher UI thread, even with our page closed.
 * Hook the dispatch, BEFORE the stock handler's re-pairing early return. */
#include "cfw.h"

int cfw_head_emit(customCfwContext *ctx, uint8_t state, uint8_t source) {
    if (state == ctx->head_state) return 0;
    if (!cfw_gesture(ctx, state == HEAD_UP ? GEST_HEAD_UP : GEST_HEAD_DOWN, source)) return 0;
    ctx->head_state = state;
    return 1;
}

void cfw_head_probe(customCfwContext *ctx) {
    if (!cfw_ram8(NECK_BOUND)) { ctx->probe_active = 0; ctx->probe_seen = 0xffu; return; }
    ctx->probe_active = 1;
    ctx->probe_seen = 0;
    ctx->probe_deadline = fw_tick() + HEAD_PROBE_MS;
    fw_neck_debug_head_up();
    fw_neck_debug_head_down();
}

void cfw_head_hook(void *handler, const TIONativeMessage *message) {
    customCfwContext *ctx = cfw_ctx_peek();
    uint32_t direction = message ? message->reserved : 0u;
    if (ctx && ctx->probe_active && message && message->id == 0x1du) {
        ctx->probe_seen++;
        return;
    }
    if (ctx && ctx->queried && message && message->id == 0x1du &&
        (direction == HEAD_DOWN || direction == HEAD_UP)) {
        ctx->head_events++;
        ctx->head_direction = (uint8_t)direction;
        cfw_head_emit(ctx, (uint8_t)direction, HEAD_SRC_STOCK);
        /* Do not depend on the sleeping page timer or stock wake processing. */
        cfw_uplink_flush(ctx);
    }
    /* Preserve every stock check and side effect, including rebond and DND. */
    fw_handle_head(handler, message);
}

void cfw_head_tick(customCfwContext *ctx) {
    if (ctx->probe_active && (ctx->probe_seen >= 2 || (int32_t)(fw_tick() - ctx->probe_deadline) >= 0)) {
        ctx->probe_active = 0;
        cfw_send_diag(ctx);
    }
    uint8_t pending = ctx->head_pending;
    if (!pending) return;
    ctx->head_pending = 0;
    if (!cfw_head_emit(ctx, pending, HEAD_SRC_CFW) || pending != HEAD_UP) return;
    if (fw_display_is_screen_on() || fw_focus_mode()) return;
    void *monitor = fw_sysstate_monitor();
    if (monitor) fw_headup_screen_on(monitor);
}

void cfw_head_angle(customCfwContext *ctx, uint8_t angle) {
    if (angle > 90u) angle = 90u;
    ctx->head_angle = angle;
    ctx->head_armed = 1;
    cfw_sensor_acquire(ctx, SENSOR_HEAD);
    ctx->head_config_status = 2;
    void *monitor = fw_sysstate_monitor();
    if (!monitor) return;
    int32_t enabled = 0, previous = -1;
    /* Avoid rewriting persistent preferences on every reconnect. */
    fw_pref_read(0x2e, &previous);
    ctx->head_config_status = 3;
    if (previous != angle && fw_pref_write(0x2e, angle) != 0) return;
    fw_pref_read(0x2d, &enabled);
    ctx->head_config_status = 4;
    if (enabled != 1 && fw_pref_write(0x2d, 1) != 0) return;
    /* Apply even when unchanged: the sensor may have restarted. */
    fw_apply_wakeup(monitor);
    ctx->head_config_status = 1; /* stock apply returned; not a sensor ACK */
}

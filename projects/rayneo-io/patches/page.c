#include "cfw.h"

static void cfw_timer_cb(void *timer) {
    (void)timer;
    customCfwContext *ctx = cfw_ctx_peek();
    if (ctx) cfw_page_tick(ctx);
}

void cfw_page_ensure_ui(customCfwContext *ctx) {
    if (!ctx->page_root) {
        void *disp = fw_display_default();
        void *screen = disp ? fw_screen_active(disp) : 0;
        if (!screen) return;
        void *root = fw_obj_create(screen);
        if (!root) return;
        fw_obj_remove_style_all(root);
        fw_obj_remove_flag(root, LV_FLAG_SCROLLABLE);
        fw_obj_set_scrollbar_mode(root, LV_SCROLLBAR_OFF);
        fw_obj_set_size(root, CFW_W, CFW_H);
        fw_obj_set_pos(root, 0, 0);
        fw_obj_add_flag(root, LV_FLAG_HIDDEN);
        ctx->page_root = root;
    }
    for (unsigned e = 0; e < 2; e++) {
        cfw_lens *L = &ctx->lens[e];
        L->bit = e ? LENS_RIGHT : LENS_LEFT;
        if (L->canvas) continue;
        uint8_t *buf = (uint8_t *)fw_memalign(16, (uint32_t)CFW_W * CFW_H);
        if (!buf) continue;
        cfw_zero(buf, (uint32_t)CFW_W * CFW_H);
        L->canvas = buf;
        L->base = (uint8_t *)fw_memalign(16, (uint32_t)CFW_W * CFW_H);
        L->base_valid = 0;
    }
    cfw_page_ensure_timer(ctx);
    if (!ctx->screen_cb_registered) {
        ctx->screen_cb_registered = 1;
        fw_screen_state_register((void *)cfw_screen_state_cb, "glassly", 0, ctx);
    }
}

void cfw_screen_state_cb(int old_state, int new_state, int reason) {
    (void)reason;
    customCfwContext *ctx = cfw_ctx_peek();
    if (ctx && !old_state && new_state) ctx->wake_pending = 1;
}

void cfw_page_ensure_timer(customCfwContext *ctx) {
    if (!ctx->timer) ctx->timer = fw_timer_create((void *)cfw_timer_cb, 25, 0);
}

int cfw_page_open(customCfwContext *ctx, uint8_t *reason) {
    *reason = PAGE_OK;
    if (ctx->page_open) {
        ctx->lease_deadline = fw_tick() + PAGE_LEASE_MS;
        return 1;
    }
    if (!fw_business_idle()) { *reason = PAGE_BUSY; return 0; }
    cfw_page_ensure_ui(ctx);
    if (!ctx->page_root || (!ctx->lens[0].canvas && !ctx->lens[1].canvas)) { *reason = PAGE_BUSY; return 0; }
    fw_obj_remove_flag(ctx->page_root, LV_FLAG_HIDDEN);
    ctx->page_open = 1;
    ctx->crown_accum = 0;
    ctx->keyq_r = ctx->keyq_w = 0;
    cfw_input_wheel_listen(ctx, 1);
    cfw_input_btn_listen(ctx);
    ctx->lease_deadline = fw_tick() + PAGE_LEASE_MS;
    ctx->disp_wake_tick = 0;
    (void)cfw_disp_wake(ctx);
    fw_report_activity();
    cfw_disp_pass(1);
    ctx->disp_pattern = 0;
    ctx->disp_clear = 1;
    ctx->disp_own = 1;
    ctx->disp_pan_pending = 0;
    cfw_page_present(ctx);
    return 1;
}

void cfw_page_close(customCfwContext *ctx, uint8_t reason) {
    if (reason == PAGE_LEASE) cfw_compass_stop(ctx);
    ctx->disp_power_tick = 0;
    cfw_disp_keep_power(ctx);
    ctx->disp_own = 0;
    ctx->disp_pattern = 0;
    cfw_anim_stop(ctx);
    cfw_input_wheel_listen(ctx, 0);
    if (ctx->page_root) fw_obj_add_flag(ctx->page_root, LV_FLAG_HIDDEN);
    ctx->wake_takeover = reason == PAGE_LEASE && !ctx->page_by_takeover && (ctx->lens[0].last_show_valid || ctx->lens[1].last_show_valid);
    ctx->page_by_takeover = 0;
    for (unsigned e = 0; e < 2; e++) {
        cfw_lens *L = &ctx->lens[e];
        if (L->canvas) cfw_zero(L->canvas, (uint32_t)CFW_W * CFW_H);
        L->canvas_valid = 0;
    }
    ctx->page_open = 0;
    cfw_disp_pass(0);
    void *disp = fw_display_default();
    void *screen = disp ? fw_screen_active(disp) : 0;
    if (screen) fw_obj_invalidate(screen);
    fw_report_activity();
    cfw_send_page_state(ctx, 0, reason);
}

static void cfw_page_wake(customCfwContext *ctx) {
    if (ctx->page_open) {
        ctx->disp_clear = 1;
        ctx->disp_dirty = 1;
        cfw_page_present(ctx);
        return;
    }
    if (!ctx->wake_takeover) return;
    ctx->wake_takeover = 0;
    if (!cfw_link_up()) return;
    uint8_t reason;
    if (!cfw_page_open(ctx, &reason)) return;
    ctx->page_by_takeover = 1;
    for (unsigned e = 0; e < 2; e++) {
        cfw_lens *L = &ctx->lens[e];
        if (L->last_show_valid) cfw_scene_render(ctx, L);
    }
    cfw_send_page_state(ctx, 1, PAGE_OK);
}

#define LEASE_SLEPT_MS 5000u

static void cfw_page_link_check(customCfwContext *ctx) {
    if (cfw_link_up()) { ctx->link_seen = 1; return; }
    if (!ctx->link_seen) return;
    ctx->link_seen = 0;
    ctx->queried = 0;
    if (ctx->page_open) cfw_page_close(ctx, PAGE_LINK);
    ctx->eyes = EYES_BOTH;
    ctx->crown_step = 0;
    ctx->wake_takeover = 0;
    ctx->page_by_takeover = 0;
    cfw_compass_stop(ctx);
    cfw_imu_link_lost(ctx);
    ctx->uplink_head = ctx->uplink_tail;
}

static void cfw_page_service(customCfwContext *ctx) {
    cfw_input_poll(ctx);
    cfw_anim_tick(ctx);
    uint32_t now = fw_tick();
    if ((int32_t)(now - ctx->lease_deadline) >= 0) {
        int scene = ctx->lens[0].last_show_valid || ctx->lens[1].last_show_valid;
        if (now - ctx->lease_deadline > LEASE_SLEPT_MS && scene && !ctx->page_by_takeover && cfw_link_up()) {
            ctx->page_by_takeover = 1;
            ctx->lease_deadline = now + PAGE_LEASE_MS;
            ctx->disp_dirty = 1;
            cfw_page_present(ctx);
            cfw_send_page_state(ctx, 1, PAGE_OK);
        } else {
            cfw_page_close(ctx, PAGE_LEASE);
            return;
        }
    }
    if (ctx->disp_pan_pending && (now - ctx->disp_pan_tick) > PRESENT_RETRY_MS) ctx->disp_pan_pending = 0;
    cfw_disp_keep_power(ctx);
    if (ctx->disp_dirty && !ctx->disp_pan_pending) cfw_page_present(ctx);
}

void cfw_page_tick(customCfwContext *ctx) {
    cfw_page_link_check(ctx);
    if (ctx->wake_pending) { ctx->wake_pending = 0; cfw_page_wake(ctx); }
    cfw_head_tick(ctx);
    cfw_compass_tick(ctx);
    cfw_imu_tick(ctx);
    cfw_uplink_flush(ctx);
    if (ctx->page_open) cfw_page_service(ctx);
    cfw_uplink_flush(ctx);
}

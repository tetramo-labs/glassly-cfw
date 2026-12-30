#include "cfw.h"
#include "pixels.h"

#define FBD_FD         0x00u
#define FBD_FMT        0x04u
#define FBD_XRES       0x06u
#define FBD_YRES       0x08u
#define FBD_NPLANES    0x0au
#define FBD_PINFO      0x0cu
#define FBD_FBMEM      0x0cu
#define FBD_FBLEN      0x10u
#define FBD_STRIDE     0x14u
#define FBD_DISPLAY    0x16u
#define FBD_BPP        0x17u
#define FBD_XRES_V     0x18u
#define FBD_YRES_V     0x1cu
#define FBD_XOFF       0x20u
#define FBD_YOFF       0x24u
#define FBD_MAP        0x28u
#define FBD_BUF2       0x2cu
#define FBD_YOFF2      0x30u
#define FBD_CF         0xfcu
#define FBD_W          0x100u
#define FBD_H          0x104u
#define FBD_DSTRIDE    0x108u
#define FBD_REFR_PASS  CFW_BASE_REFR_PASS
#define FBIO_AREA      0xfau
#define FBIO_DEPTH     0x106u
#define FBIO_PAN       0x2818u
#define FBIO_COMMIT    0x107u
#define FBIO_POWER     0x102u
#define DEPTH_BOUNDS_LEN CFW_BASE_DEPTH_BOUNDS
#define G4_LEFT        FWA_G4_LEFT
#define G4_RIGHT       FWA_G4_RIGHT
#define G4_STRIDE      0x12eu
#define G4_ROWS        280u
#define G4_SIZE        0x14a50u
#define G4_PX_BYTES    270u
#define G4_MARGIN      16u
#define LCDC_STATE     FWA_LCDC_STATE
#define LCDC_FRAME_PENDING FWA_LCDC_FRAME_PENDING
#define LCDC_KIND      CFW_BASE_LCDC_KIND
#define LCDC_COMPOSED  CFW_BASE_LCDC_COMPOSED
#define LCDC_EYE_SHIFTS (CFW_BASE_LCDC_COL_OFFSETS + 2u)
#define DISP_MODE_DEPTH 2
#define PX_PER_G4_BYTE 2
#define DISP_POWER_REFUSED (-16)
#define DISP_WAKE_MS 1000u
#define DISP_POWER_MS 250u

static uint8_t *disp_driver(void **disp_out) {
    void *disp = fw_display_default();
    if (disp_out) *disp_out = disp;
    return disp ? (uint8_t *)fw_display_driver_data(disp) : 0;
}

static uint32_t ld32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t ld16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static int disp_fb_pattern(uint8_t *d, int touch_bounds) {
    uint8_t *map = (uint8_t *)ld32(d + FBD_MAP);
    uint32_t w = ld32(d + FBD_W), h = ld32(d + FBD_H), stride = ld32(d + FBD_DSTRIDE);
    uint8_t bpp = d[FBD_BPP];
    int fd = (int)ld32(d + FBD_FD);
    if (!map || !w || !h || fd < 0) return -1;
    for (uint32_t y = 0; y < h; y++) {
        uint8_t *row = map + y * stride;
        for (uint32_t x = 0; x < w; x++) {
            uint32_t level = (x * 16u) / w;
            uint8_t g = (uint8_t)(level * 17u);
            if (x >= 200 && x < 260 && y >= 60 && y < 120) g = 255;
            if (bpp == 16) {
                uint16_t v = (uint16_t)(((g >> 3) << 11) | ((g >> 2) << 5) | (g >> 3));
                row[x * 2] = (uint8_t)v; row[x * 2 + 1] = (uint8_t)(v >> 8);
            } else if (bpp == 32) {
                row[x * 4] = g; row[x * 4 + 1] = g; row[x * 4 + 2] = g; row[x * 4 + 3] = 0xff;
            } else {
                row[x] = g;
            }
        }
    }
    uint16_t area[4] = {0, 0, (uint16_t)w, (uint16_t)h};
    uint8_t bounds[DEPTH_BOUNDS_LEN];
    cfw_zero(bounds, sizeof(bounds));
    (void)fw_ioctl(fd, FBIO_AREA, area);
    if (touch_bounds) (void)fw_ioctl(fd, FBIO_DEPTH, bounds);
    cfw_put32(d + FBD_YOFF, 0);
    int rc = fw_ioctl(fd, FBIO_PAN, d + FBD_PINFO);
    (void)fw_ioctl(fd, FBIO_COMMIT, 0);
    return rc;
}

static void g4_set(uint8_t *buf, uint32_t x, uint32_t y, uint8_t level) {
    if (x >= 540 || y >= G4_ROWS) return;
    uint8_t *b = buf + y * G4_STRIDE + G4_MARGIN + (x >> 1);
    if (x & 1) *b = (uint8_t)((*b & 0xf0) | level);
    else *b = (uint8_t)((*b & 0x0f) | (level << 4));
}

static void g4_rect(uint8_t *buf, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint8_t level) {
    for (uint32_t y = y0; y < y0 + h; y++)
        for (uint32_t x = x0; x < x0 + w; x++) g4_set(buf, x, y, level);
}

static void disp_fill_dual_pattern(customCfwContext *ctx) {
    uint8_t *eye[2] = {(uint8_t *)G4_LEFT, (uint8_t *)G4_RIGHT};
    for (unsigned e = 0; e < 2; e++) {
        uint8_t *buf = eye[e];
        cfw_zero(buf, G4_SIZE);
        g4_rect(buf, 0, 0, 540, G4_ROWS, 3);
        g4_rect(buf, 0, 0, 540, 4, 15); g4_rect(buf, 0, G4_ROWS - 4, 540, 4, 15);
        g4_rect(buf, 0, 0, 4, G4_ROWS, 15); g4_rect(buf, 536, 0, 4, G4_ROWS, 15);
        for (uint32_t y = 20; y < G4_ROWS; y += 20)
            g4_rect(buf, 8, y, 8 + (y / 20) * 8, 2, 15);
        for (uint32_t i = 0; i < 16; i++)
            g4_rect(buf, 150 + i * 15, 230, 15, 20, (uint8_t)i);
        if (e == 0) {
            g4_rect(buf, 40, 40, 80, 60, 15);
            for (uint32_t t = 0; t < 540; t++) { g4_set(buf, t, (t * G4_ROWS) / 540, 15); g4_set(buf, t, (t * G4_ROWS) / 540 + 1, 15); }
        } else {
            g4_rect(buf, 420, 40, 80, 60, 15);
            for (uint32_t t = 0; t < 540; t++) { g4_set(buf, 539 - t, (t * G4_ROWS) / 540, 15); g4_set(buf, 539 - t, (t * G4_ROWS) / 540 + 1, 15); }
        }
    }
    fw_lcdc_cache_sync((void *)G4_LEFT, G4_SIZE);
    fw_lcdc_cache_sync((void *)G4_RIGHT, G4_SIZE);
    ctx->disp_clear = 1;
}

static int disp_dual_pattern(customCfwContext *ctx) {
    disp_fill_dual_pattern(ctx);
    fw_lcdc_dual_update_full((void *)G4_LEFT);
    return 0;
}

static uint8_t disp_lit_eyes(const customCfwContext *ctx) {
    uint8_t lit = (uint8_t)(ctx->eyes & EYES_BOTH);
    return lit ? lit : (uint8_t)EYES_BOTH;
}

static void disp_compose_eyes(customCfwContext *ctx, uint8_t *const eye[2]) {
    uint8_t lit = disp_lit_eyes(ctx);
    if (ctx->disp_clear) {
        ctx->disp_clear = 0;
        cfw_zero(eye[0], G4_SIZE);
        cfw_zero(eye[1], G4_SIZE);
        ctx->eyes_blank = EYES_BOTH;
    }
    for (unsigned e = 0; e < 2; e++) {
        uint8_t bit = (uint8_t)(1u << e);
        uint8_t *buf = eye[e];
        const uint8_t *src = ctx->lens[e].canvas ? ctx->lens[e].canvas : ctx->lens[e ^ 1].canvas;
        if (!(lit & bit) || !src) {
            if (!(ctx->eyes_blank & bit)) cfw_zero(buf, G4_SIZE);
            ctx->eyes_blank |= bit;
            continue;
        }
        ctx->eyes_blank &= (uint8_t)~bit;
        for (uint32_t y = 0; y < CFW_H; y++) cfw_pack_l8_row(buf + y * G4_STRIDE + G4_MARGIN, src + y * CFW_W);
    }
}

static void disp_compose_scene(customCfwContext *ctx) {
    uint8_t *const eye[2] = {(uint8_t *)G4_LEFT, (uint8_t *)G4_RIGHT};
    disp_compose_eyes(ctx, eye);
    fw_lcdc_cache_sync((void *)G4_LEFT, G4_SIZE);
    fw_lcdc_cache_sync((void *)G4_RIGHT, G4_SIZE);
}

void cfw_disp_eyes(customCfwContext *ctx, uint8_t mask) {
    mask = (uint8_t)(mask & EYES_BOTH);
    ctx->eyes = mask ? mask : (uint8_t)EYES_BOTH;
    cfw_page_present(ctx);
}

void cfw_disp_pass(int on) {
    uint8_t *d = disp_driver(0);
    if (d) d[FBD_REFR_PASS] = on ? 1 : 0;
}

// external(RayNeo firmware): the panel is powered on only when the stock screen state changes, so a page opened after the timeout would stay black.
int cfw_disp_wake(customCfwContext *ctx) {
    if (fw_panel_power()) return 1;
    uint32_t now = fw_tick();
    if (ctx->disp_wake_tick && now - ctx->disp_wake_tick < DISP_WAKE_MS) return 0;
    ctx->disp_wake_tick = now ? now : 1u;
    if (fw_hall_folded() || fw_focus_mode()) return 0;
    fw_display_screen_on();
    if (!fw_panel_power() && fw_display_is_screen_on()) {
        uint8_t *d = disp_driver(0);
        int fd = d ? (int)ld32(d + FBD_FD) : -1;
        if (fd >= 0) (void)fw_ioctl(fd, FBIO_POWER, (void *)(uintptr_t)1);
    }
    return fw_panel_power() != 0;
}

// external(RayNeo firmware): after a refused power-off the display thread drops every queued present.
void cfw_disp_keep_power(customCfwContext *ctx) {
    if (!ctx->disp_own || fw_fb_get_power() || !fw_panel_power() || fw_hall_folded()) return;
    uint32_t now = fw_tick();
    if (ctx->disp_power_tick && now - ctx->disp_power_tick < DISP_POWER_MS) return;
    ctx->disp_power_tick = now ? now : 1u;
    uint8_t *d = disp_driver(0);
    int fd = d ? (int)ld32(d + FBD_FD) : -1;
    if (fd >= 0) (void)fw_ioctl(fd, FBIO_POWER, (void *)(uintptr_t)1);
}

void cfw_page_present(customCfwContext *ctx) {
    ctx->disp_dirty = 1;
    if (ctx->disp_hold) { ctx->present_gate |= GATE_HOLD; return; }
    if (!ctx->page_open) return;
    // external(RayNeo firmware): the screen timeout runs on under the page and drops the panel to its idle refresh unless the display manager sees activity.
    uint32_t now = fw_tick();
    if (!ctx->activity_tick || now - ctx->activity_tick >= 1000u) { ctx->activity_tick = now; fw_report_activity(); }
    if (!ctx->disp_own) { ctx->present_gate |= GATE_NOT_OWN; return; }
    if (!fw_fb_get_power() && !cfw_disp_wake(ctx)) { ctx->present_gate |= GATE_NO_POWER; return; }
    if (ctx->disp_pan_pending) { ctx->present_gate |= GATE_PENDING; return; }
    // external(RayNeo firmware): a present can be dropped while the power flag reads 0, so it is re-armed.
    if (!fw_fb_get_power()) {
        ctx->present_gate |= GATE_NO_POWER;
        if (ctx->tuning & TUNE_PRESENT_GATED) return;
    }
    uint8_t *d = disp_driver(0);
    if (!d) { ctx->present_gate |= GATE_NO_DRIVER; return; }
    int fd = (int)ld32(d + FBD_FD);
    if (fd < 0) { ctx->present_gate |= GATE_NO_FD; return; }
    ctx->disp_pan_pending = 1;
    ctx->disp_pan_tick = fw_tick();
    ctx->pan_requests++;
    (void)fw_ioctl(fd, FBIO_PAN, d + FBD_PINFO);
    (void)fw_ioctl(fd, FBIO_COMMIT, 0);
}

static int8_t disp_eye_shift(int disp_mode, int parallax) {
    if (disp_mode < DISP_MODE_DEPTH) return 0;
    int bytes = parallax / PX_PER_G4_BYTE;
    if (bytes > (int)G4_MARGIN) return (int8_t)G4_MARGIN;
    if (bytes < -(int)G4_MARGIN) return (int8_t)-(int)G4_MARGIN;
    return (int8_t)bytes;
}

// external(RayNeo firmware): a requested power change that never happens stalls the UI for 10 s.
void cfw_lcdc_hook(void *src, void *area, uint32_t c, uint32_t flag, void *depth) {
    customCfwContext *ctx = cfw_ctx_peek();
    if (ctx && ctx->disp_own && (!fw_panel_power() || (flag && !fw_fb_get_power() && fw_hall_folded()))) {
        fw_lcdc_layer_update(src, area, c, flag, depth);
        ctx->disp_clear = 1;
        ctx->disp_dirty = 1;
        ctx->disp_pan_pending = 0;
        if (flag) cfw_post_wake(ctx);
        return;
    }
    if (ctx && ctx->disp_own) {
        if (flag && !fw_fb_get_power()) fw_fb_power_done(0, DISP_POWER_REFUSED);
        uint32_t t0 = fw_tick();
        if (ctx->disp_dirty && !ctx->disp_hold) {
            ctx->disp_dirty = 0;
            if (ctx->disp_pattern) disp_fill_dual_pattern(ctx); else disp_compose_scene(ctx);
        }
        uint32_t t1 = fw_tick();
        if (t1 - t0 > ctx->hook_compose_max_ms) ctx->hook_compose_max_ms = t1 - t0 > 255u ? 255u : (uint8_t)(t1 - t0);
        // external(RayNeo firmware): the full dual update drifts a row per frame, so the pair goes through the partial one.
        volatile uint8_t *lcdc = (volatile uint8_t *)LCDC_STATE;
        int8_t yoffset = (int8_t)fw_fb_pan_yoffset();
        if ((int8_t)lcdc[0] != yoffset) {
            fw_lcdc_clear_display();
            lcdc[0] = (uint8_t)yoffset;
        }
        fw_lcdc_update_depth_col_offset(0);
        int disp_mode = fw_fb_disp_mode();
        lcdc[LCDC_EYE_SHIFTS] = (uint8_t)disp_eye_shift(disp_mode, fw_fb_left_parallax());
        lcdc[LCDC_EYE_SHIFTS + 1] = (uint8_t)disp_eye_shift(disp_mode, fw_fb_right_parallax());
        lcdc[LCDC_KIND] = 3;
        lcdc[LCDC_COMPOSED] = 1;
        fw_lcdc_update_self();
        uint32_t t2 = fw_tick();
        if (t2 - t1 > ctx->hook_update_max_ms) ctx->hook_update_max_ms = t2 - t1 > 255u ? 255u : (uint8_t)(t2 - t1);
        ctx->presented++;
        ctx->disp_pan_pending = 0;
        if (ctx->anim_active && !(ctx->tuning & TUNE_NO_WAKE)) cfw_post_wake(ctx);
        return;
    }
    fw_lcdc_layer_update(src, area, c, flag, depth);
}

void cfw_display_probe(customCfwContext *ctx, uint8_t mode) {
    void *disp = 0;
    uint8_t *d = disp_driver(&disp);
    int rc = 0;
    if (!d) {
        rc = -2;
    } else {
        switch (mode) {
        case DISP_REPORT: break;
        case DISP_FB_PATTERN:   rc = ctx->page_open ? disp_fb_pattern(d, 1) : -3; break;
        case DISP_FB_KEEP_BOUNDS: rc = ctx->page_open ? disp_fb_pattern(d, 0) : -3; break;
        case DISP_DUAL_PATTERN: rc = ctx->page_open ? disp_dual_pattern(ctx) : -3; break;
        case DISP_OWN:
            if (!ctx->page_open) { rc = -3; break; }
            ctx->disp_pattern = 1;
            ctx->disp_own = 1;
            cfw_page_present(ctx);
            break;
        case DISP_RELEASE:
            ctx->disp_pattern = 0;
            cfw_page_present(ctx);
            break;
        case DISP_PASS_ON:  d[FBD_REFR_PASS] = 1; break;
        case DISP_PASS_OFF: d[FBD_REFR_PASS] = 0; break;
        case DISP_SCREEN_OFF: fw_screen_force_off(); break;
        default: rc = -4; break;
        }
    }
    uint8_t b[112];
    uint8_t *p = b;
    *p++ = RPL_DISP;
    *p++ = mode;
    *p++ = (uint8_t)rc;
    cfw_put32(p, (uint32_t)(uintptr_t)disp); p += 4;
    cfw_put32(p, (uint32_t)(uintptr_t)d); p += 4;
    if (d) {
        cfw_put32(p, ld32(d + FBD_FD)); p += 4;
        *p++ = d[FBD_FMT];
        cfw_put16(p, ld16(d + FBD_XRES)); p += 2;
        cfw_put16(p, ld16(d + FBD_YRES)); p += 2;
        *p++ = d[FBD_NPLANES];
        cfw_put32(p, ld32(d + FBD_FBMEM)); p += 4;
        cfw_put32(p, ld32(d + FBD_FBLEN)); p += 4;
        cfw_put16(p, ld16(d + FBD_STRIDE)); p += 2;
        *p++ = d[FBD_DISPLAY];
        *p++ = d[FBD_BPP];
        cfw_put32(p, ld32(d + FBD_XRES_V)); p += 4;
        cfw_put32(p, ld32(d + FBD_YRES_V)); p += 4;
        cfw_put32(p, ld32(d + FBD_XOFF)); p += 4;
        cfw_put32(p, ld32(d + FBD_YOFF)); p += 4;
        cfw_put32(p, ld32(d + FBD_MAP)); p += 4;
        cfw_put32(p, ld32(d + FBD_BUF2)); p += 4;
        cfw_put32(p, ld32(d + FBD_YOFF2)); p += 4;
        *p++ = d[FBD_CF];
        cfw_put32(p, ld32(d + FBD_W)); p += 4;
        cfw_put32(p, ld32(d + FBD_H)); p += 4;
        cfw_put32(p, ld32(d + FBD_DSTRIDE)); p += 4;
        *p++ = d[FBD_REFR_PASS];
    } else {
        cfw_zero(p, 69); p += 69;
    }
    cfw_put32(p, (uint32_t)fw_fb_left_parallax()); p += 4;
    cfw_put32(p, (uint32_t)fw_fb_right_parallax()); p += 4;
    cfw_put32(p, (uint32_t)fw_fb_depth_mode()); p += 4;
    cfw_put32(p, (uint32_t)fw_fb_disp_mode()); p += 4;
    const uint8_t *lcdc = (const uint8_t *)LCDC_STATE;
    for (unsigned i = 0; i < 4; i++) *p++ = lcdc[CFW_BASE_LCDC_COL_OFFSETS + i];
    *p++ = (uint8_t)(fw_fb_get_power() != 0);
    *p++ = ctx->page_open; *p++ = ctx->disp_own; *p++ = ctx->disp_dirty; *p++ = ctx->disp_pan_pending;
    *p++ = ctx->wake_takeover; *p++ = ctx->screen_cb_registered;
    *p++ = (uint8_t)(fw_display_is_screen_on() != 0);
    *p++ = disp_lit_eyes(ctx);
    *p++ = ctx->eyes_blank;
    *p++ = (uint8_t)fw_panel_power();
    *p++ = (uint8_t)fw_hall_folded();
    cfw_uplink_push(ctx, b, (uint8_t)(p - b));
}

#pragma once
#include "lens_panel.h"

#define PANEL_W IMAGE_W
#define PANEL_H IMAGE_H
#define PANEL_STRIDE IMAGE_STRIDE
#define PANEL_BYTES IMAGE_BYTES

static uint8_t g_panel[IMAGE_BYTES] __attribute__((aligned(4)));
static uint8_t *g_panel_ptr = g_panel;
#define FW_DISPLAY_FB g_panel_ptr

static int g_flushes, g_queues, g_queue_fail, g_idle_ends;
static void stub_flush(void *desc) { (void)desc; g_flushes++; }
#define FW_FLUSH stub_flush
static int stub_queue(uint32_t a, uint32_t b, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
    (void)a; (void)b; (void)x0; (void)y0; (void)x1; (void)y1;
    g_queues++;
    return g_queue_fail;
}
#define FW_DISPLAY_QUEUE stub_queue
static int lens_idle_end(customCfwContext *ctx) { (void)ctx; g_idle_ends++; return 1; }
static int lens_black_keyframe(const uint8_t *buf) {
    for (uint32_t i = 0; i < IMAGE_BYTES; i++) if (buf[i]) return 0;
    return 1;
}

#define GLYPH_W 10
#define GLYPH_H 20
static uint8_t g_font[64];
static int g_unknown_letter;
static int stub_glyph(const uint8_t *font, uint32_t letter, uint32_t next, uint8_t *dsc, const uint8_t **bitmap) {
    (void)font; (void)next;
    dsc[CFW_GLYPH_ADV_W] = GLYPH_W; dsc[CFW_GLYPH_ADV_W + 1] = 0;
    *bitmap = 0;
    return !(g_unknown_letter && letter > 127u);
}
#undef CFW_FONT20_ROOT
#undef CFW_FONT_RELEASE
#define CFW_FONT20_ROOT ((const uint8_t *)g_font)
#define CFW_FONT_RELEASE(dsc) ((void)(dsc))
#define cfw_builtin_glyph stub_glyph

#define DRAWN_LINES 4
static struct { char text[128]; int x, y; } g_drawn[DRAWN_LINES];
static int g_drawn_n;
static int stub_draw(uint8_t *buf, uint32_t stride, uint32_t w, uint32_t h, const uint8_t *src, uint32_t len,
                     cfw_rectlist *rl, uint32_t *tokens, uint32_t max_tokens) {
    (void)rl; (void)tokens; (void)max_tokens;
    uint32_t n = src[5];
    if (len != 6u + n || g_drawn_n == DRAWN_LINES) return -1;
    for (uint32_t i = 0; i < n; i++) g_drawn[g_drawn_n].text[i] = (char)src[6u + i];
    g_drawn[g_drawn_n].text[n] = 0;
    g_drawn[g_drawn_n].x = (int16_t)rd16(src);
    g_drawn[g_drawn_n++].y = (int16_t)rd16(src + 2);
    stub_box(buf, stride, w, h, (int16_t)rd16(src), (int16_t)rd16(src + 2), GLYPH_W * (int32_t)n, GLYPH_H, src[4] & 15u);
    return 0;
}
#define cfw_builtin_draw_string_unleased stub_draw

static int g_screen, g_screen_w, g_screen_h, g_styles;
static void *stub_create(void *parent) { return parent ? &g_screen : 0; }
static void stub_size(void *obj, int32_t w, int32_t h) { (void)obj; g_screen_w = w; g_screen_h = h; }
static void stub_pos(void *obj, int32_t x, int32_t y) { (void)obj; (void)x; (void)y; }
static void stub_flag(void *obj, uint32_t flag) { (void)obj; (void)flag; }
static void stub_style(void *obj, uint32_t value, uint32_t selector) { (void)obj; (void)value; (void)selector; g_styles++; }
#define OFFLINE_OBJ_CREATE stub_create
#define OFFLINE_OBJ_SET_SIZE stub_size
#define OFFLINE_OBJ_SET_POS stub_pos
#define OFFLINE_OBJ_REMOVE_FLAG stub_flag
#define OFFLINE_OBJ_BG_COLOR stub_style
#define OFFLINE_OBJ_BG_OPACITY stub_style
#define OFFLINE_OBJ_BORDER_WIDTH stub_style
#define OFFLINE_OBJ_RADIUS stub_style

static uint32_t g_hour, g_minute, g_clock_mode, g_close_seconds;
static void stub_calendar(uint32_t *calendar) {
    for (int i = 0; i < 10; i++) calendar[i] = 0;
    calendar[6] = g_hour; calendar[7] = g_minute;
}
static int g_saves;
static void stub_save(void) { g_saves++; }
static uint32_t stub_close_seconds(void) { return g_close_seconds; }
#define OFFLINE_CALENDAR stub_calendar
#define OFFLINE_CLOCK_MODE g_clock_mode
#define OFFLINE_SAVE_UNITS stub_save
#define OFFLINE_CLOSE_SECONDS stub_close_seconds

static int g_shares, g_share_fail, g_closes;
static uint8_t g_shared[5];
static int stub_refresh(uint32_t app, const void *data, uint32_t len, uint32_t extra) {
    (void)app; (void)extra;
    for (uint32_t i = 0; i < len && i < sizeof g_shared; i++) g_shared[i] = ((const uint8_t *)data)[i];
    g_shares++;
    return g_share_fail;
}
static int stub_close(uint32_t app, const void *data, uint32_t len, uint32_t extra) {
    (void)app; (void)data; (void)len; (void)extra;
    g_closes++;
    return 0;
}
#define OFFLINE_REFRESH_BOTH stub_refresh
#define OFFLINE_CLOSE_BOTH stub_close

static const char *g_label;
static uint32_t stub_text_id(const char *key) { (void)key; return 1u; }
static const char *stub_text(const char *key, uint32_t id) { (void)key; (void)id; return g_label; }
#define OFFLINE_TEXT_ID stub_text_id
#define OFFLINE_TEXT stub_text
#define OFFLINE_TEXT_KEY "key"

static uint8_t g_link_flags;
static int32_t g_battery;
static void *g_page[8];
static uint32_t g_window_x, g_window_y;
static uint32_t g_saved, g_upper[375u * 80u], g_lower[105u * 80u];
#define OFFLINE_LINK_FLAGS g_link_flags
#define OFFLINE_BATTERY g_battery
#define OFFLINE_PAGE g_page
#define OFFLINE_WINDOW_X g_window_x
#define OFFLINE_WINDOW_Y g_window_y
#define OFFLINE_FRAME_SAVED g_saved
#define OFFLINE_FRAME_UPPER g_upper
#define OFFLINE_FRAME_LOWER g_lower

#include <stdint.h>
#include "cfw_context.h"
#include "scene.h"
#include "shapes.h"
#include "texture_cache.h"
#include "lens_panel.h"

typedef void *(*offline_obj_create_fn)(void *parent);
typedef void (*offline_obj_pair_fn)(void *obj, int32_t a, int32_t b);
typedef void (*offline_obj_style_fn)(void *obj, uint32_t value, uint32_t selector);
typedef void (*offline_obj_flag_fn)(void *obj, uint32_t flag);
typedef void (*offline_calendar_fn)(uint32_t *calendar);
typedef uint32_t (*offline_getter_fn)(void);
typedef void (*offline_save_fn)(void);
typedef int (*offline_request_fn)(uint32_t app, const void *data, uint32_t len, uint32_t extra);
typedef uint32_t (*offline_text_id_fn)(const char *key);
typedef const char *(*offline_text_fn)(const char *key, uint32_t id);

#ifndef OFFLINE_HOST_TEST
#define OFFLINE_OBJ_CREATE       ((offline_obj_create_fn)0x0043e5abU)
#define OFFLINE_OBJ_REMOVE_FLAG  ((offline_obj_flag_fn)0x0043e6cdU)
#define OFFLINE_OBJ_SET_POS      ((offline_obj_pair_fn)0x0043f7dfU)
#define OFFLINE_OBJ_SET_SIZE     ((offline_obj_pair_fn)0x0043fc05U)
#define OFFLINE_OBJ_BG_COLOR     ((offline_obj_style_fn)0x004419c3U)
#define OFFLINE_OBJ_BG_OPACITY   ((offline_obj_style_fn)0x004419e3U)
#define OFFLINE_OBJ_BORDER_WIDTH ((offline_obj_style_fn)0x00441a61U)
#define OFFLINE_OBJ_RADIUS       ((offline_obj_style_fn)0x00441bafU)
#define OFFLINE_CALENDAR         ((offline_calendar_fn)0x0044b983U)
#define OFFLINE_CLOCK_MODE       (*(volatile uint32_t *)0x20076668U)
#define OFFLINE_SAVE_UNITS       ((offline_save_fn)0x00487f5bU)
#define OFFLINE_CLOSE_SECONDS    ((offline_getter_fn)0x00477c97U)
#define OFFLINE_REFRESH_BOTH     ((offline_request_fn)0x0046a6f7U)
#define OFFLINE_CLOSE_BOTH       ((offline_request_fn)0x0046a77bU)
#define OFFLINE_TEXT_ID          ((offline_text_id_fn)0x0045e671U)
#define OFFLINE_TEXT             ((offline_text_fn)0x0045e5ebU)
#define OFFLINE_TEXT_KEY         ((const char *)0x0078999cU)
#define OFFLINE_LINK_FLAGS       (*(const volatile uint8_t *)0x20078504U)
#define OFFLINE_BATTERY          (*(const volatile int32_t *)0x20076c30U)
#define OFFLINE_PAGE             ((void **)0x200006b4U)
#define OFFLINE_WINDOW_X         (*(const volatile uint32_t *)0x20000744U + *(const volatile uint32_t *)0x2000074cU)
#define OFFLINE_WINDOW_Y         (*(const volatile uint32_t *)0x20000748U + *(const volatile uint32_t *)0x200777f4U)
#define OFFLINE_FRAME_SAVED      (*(volatile uint32_t *)0x202de2fcU)
#define OFFLINE_FRAME_UPPER      ((uint32_t *)0x202de300U)
#define OFFLINE_FRAME_LOWER      ((uint32_t *)0x20304720U)
#endif

#define OFFLINE_APP              1u
#define OFFLINE_ROLE_MASTER      1u
#define OFFLINE_LINK_PHONE       0x0cu
#define OFFLINE_CLOCK_12H        1u
#define OFFLINE_CLOSE_NEVER      0xff55u
#define OFFLINE_TICKS_PER_SECOND 65u
#define OFFLINE_POLL_TICKS       16u
#define OFFLINE_SCROLLABLE       0x10u
#define OFFLINE_BATTERY_UNKNOWN  255u

#define OFFLINE_EVENT_OPEN       2u
#define OFFLINE_EVENT_MESSAGE    3u
#define OFFLINE_EVENT_TICK       4u
#define OFFLINE_EVENT_CLOSE      5u
#define OFFLINE_PAGE_COVERED     0x42u
#define OFFLINE_PAGE_UNCOVERED   0x43u
#define OFFLINE_PAGE_DOUBLE_TAP  0x48u
#define OFFLINE_PAGE_SCREEN      1u
#define OFFLINE_PAGE_CALLBACK    6u

#define OFFLINE_STATE_TAG        0x5au
#define OFFLINE_STATE_BYTES      5u

#define OFFLINE_WINDOW_W         576
#define OFFLINE_WINDOW_H         288
#define OFFLINE_WINDOW_X_MAX     64u
#define OFFLINE_WINDOW_Y_MAX     192u
#define OFFLINE_UPPER_ROWS       375u
#define OFFLINE_ROW_WORDS        (PANEL_STRIDE / 4u)
#define OFFLINE_SAVED_MAGIC      0x4b454550u
#define OFFLINE_INK              (15u | CFW_TEXTURE_OPT_TRANSPARENT)
#define OFFLINE_EDGE_INK         8u
#define OFFLINE_PILL_H           36
#define OFFLINE_PILL_PAD         18
#define OFFLINE_PILL_BOTTOM      8
#define OFFLINE_LINE_GAP         12
#define OFFLINE_TEXT_MAX         96u
#define OFFLINE_LABEL_MAX        64u
#define OFFLINE_LABEL_ENGLISH    "Bluetooth disconnected"

CFW_CAVE static uint32_t *offline_frame_row(uint32_t y) {
    return y < OFFLINE_UPPER_ROWS ? OFFLINE_FRAME_UPPER + y * OFFLINE_ROW_WORDS
                                  : OFFLINE_FRAME_LOWER + (y - OFFLINE_UPPER_ROWS) * OFFLINE_ROW_WORDS;
}

CFW_CAVE static void offline_save_frame(const uint8_t *shadow) {
    if (lens_black_keyframe(shadow)) return;
    const uint32_t *from = (const uint32_t *)(const void *)shadow;
    OFFLINE_FRAME_SAVED = 0u;
    for (uint32_t y = 0; y < PANEL_H; y++) {
        uint32_t *to = offline_frame_row(y);
        for (uint32_t i = 0; i < OFFLINE_ROW_WORDS; i++) to[i] = *from++;
    }
    OFFLINE_FRAME_SAVED = OFFLINE_SAVED_MAGIC;
}

CFW_CAVE static void cfw_offline_settled(customCfwContext *ctx, const uint8_t *shadow) {
    cfw_cache *sc = cfw_cache_peek(ctx);
    if (sc == 0 || shadow == 0 || !sc->keepsake || sc->anim_active || sc->fb != shadow) return;
    sc->keepsake = 0u;
    offline_save_frame(shadow);
}

CFW_CAVE static int32_t offline_text_width(const uint8_t *text, uint32_t len) {
    const uint8_t *font = CFW_FONT20_ROOT;
    if (font == 0) return 0;
    int32_t width = 0;
    uint32_t pos = 0;
    while (pos < len) {
        uint32_t used, letter, after = 0, after_used;
        if (!cfw_texture_utf8(text + pos, len - pos, &used, &letter)) return -1;
        pos += used;
        if (pos < len && !cfw_texture_utf8(text + pos, len - pos, &after_used, &after)) after = 0;
        uint8_t glyph[CFW_GLYPH_DSC_SIZE];
        const uint8_t *bitmap;
        if (!cfw_builtin_glyph(font, letter, after, glyph, &bitmap)) return -1;
        if (bitmap) CFW_FONT_RELEASE(glyph);
        width += (int32_t)rd16(glyph + CFW_GLYPH_ADV_W);
    }
    return width;
}

CFW_CAVE static void offline_draw_text(customCfwContext *ctx, uint8_t *fb, int32_t x, int32_t y,
                                       const uint8_t *text, uint32_t len) {
    uint8_t *record = ctx->shape_text_buf;
    record[0] = (uint8_t)x; record[1] = (uint8_t)((uint32_t)x >> 8);
    record[2] = (uint8_t)y; record[3] = (uint8_t)((uint32_t)y >> 8);
    record[4] = OFFLINE_INK;
    record[5] = (uint8_t)len;
    for (uint32_t i = 0; i < len; i++) record[6u + i] = text[i];
    cfw_rectlist drawn;
    drawn.n = 0;
    (void)cfw_builtin_draw_string_unleased(fb, PANEL_STRIDE, PANEL_W, PANEL_H, record, 6u + len, &drawn,
                                           ctx->shape_tokens, OFFLINE_TEXT_MAX);
}

CFW_CAVE static uint32_t offline_put_number(uint8_t *out, uint32_t value, int two_digits) {
    uint32_t n = 0;
    if (value >= 100u) out[n++] = (uint8_t)('0' + value / 100u);
    if (value >= 10u || two_digits) out[n++] = (uint8_t)('0' + value / 10u % 10u);
    out[n++] = (uint8_t)('0' + value % 10u);
    return n;
}

CFW_CAVE static uint32_t offline_put_time(const cfw_offline *off, uint8_t *out) {
    int twelve = OFFLINE_CLOCK_MODE == OFFLINE_CLOCK_12H;
    uint32_t hour = off->hour;
    if (twelve) hour = hour % 12u ? hour % 12u : 12u;
    uint32_t n = offline_put_number(out, hour, !twelve);
    out[n++] = ':';
    return n + offline_put_number(out + n, off->minute, 1);
}

CFW_CAVE static uint32_t offline_copy_label(const char *label, uint8_t *out) {
    uint32_t n = 0;
    while (n < OFFLINE_LABEL_MAX && label[n]) { out[n] = (uint8_t)label[n]; n++; }
    return n;
}

CFW_CAVE static uint32_t offline_put_label(const cfw_offline *off, uint8_t *out) {
    uint32_t n = off->label ? offline_copy_label(off->label, out) : 0u;
    return n && offline_text_width(out, n) > 0 ? n : offline_copy_label(OFFLINE_LABEL_ENGLISH, out);
}

CFW_CAVE static uint32_t offline_put_gap(uint8_t *out) {
    out[0] = out[1] = out[2] = ' ';
    return 3u;
}

CFW_CAVE static void offline_draw_pill(customCfwContext *ctx, uint8_t *fb, int32_t x0, int32_t y0) {
    uint8_t text[OFFLINE_TEXT_MAX];
    uint32_t len = offline_put_time(&ctx->offline, text);
    len += offline_put_gap(text + len);
    len += offline_put_label(&ctx->offline, text + len);
    int32_t text_w = offline_text_width(text, len);
    int32_t text_h = cfw_texture_s32(CFW_FONT20_ROOT + CFW_FONT_LINE_HEIGHT);
    int32_t w = text_w + 2 * OFFLINE_PILL_PAD;
    int32_t x = x0 + (OFFLINE_WINDOW_W - w) / 2;
    int32_t y = y0 + OFFLINE_WINDOW_H - OFFLINE_PILL_BOTTOM - OFFLINE_PILL_H;
    cfw_raster r = { fb, PANEL_STRIDE, (int32_t)PANEL_W, (int32_t)PANEL_H };
    rs_rrect(&r, x, y, w, OFFLINE_PILL_H, OFFLINE_PILL_H / 2, 0, 0u);
    rs_rrect(&r, x, y, w, OFFLINE_PILL_H, OFFLINE_PILL_H / 2, 1, OFFLINE_EDGE_INK);
    offline_draw_text(ctx, fb, x + OFFLINE_PILL_PAD, y + (OFFLINE_PILL_H - text_h) / 2, text, len);
}

CFW_CAVE static void offline_draw_status(customCfwContext *ctx, uint8_t *fb, int32_t x0, int32_t y0) {
    const cfw_offline *off = &ctx->offline;
    uint8_t text[OFFLINE_TEXT_MAX];
    int32_t text_h = cfw_texture_s32(CFW_FONT20_ROOT + CFW_FONT_LINE_HEIGHT);
    int32_t y = y0 + OFFLINE_WINDOW_H / 2 - text_h;
    uint32_t len = offline_put_time(off, text);
    if (off->battery <= 100u) {
        len += offline_put_gap(text + len);
        len += offline_put_number(text + len, off->battery, 0);
        text[len++] = '%';
    }
    offline_draw_text(ctx, fb, x0 + (OFFLINE_WINDOW_W - offline_text_width(text, len)) / 2, y, text, len);
    if (off->connected) return;
    len = offline_put_label(off, text);
    offline_draw_text(ctx, fb, x0 + (OFFLINE_WINDOW_W - offline_text_width(text, len)) / 2,
                      y + text_h + OFFLINE_LINE_GAP, text, len);
}

CFW_CAVE static uint32_t offline_window_offset(uint32_t offset, uint32_t max) {
    return (offset > max ? max : offset) & ~1u;
}

CFW_CAVE static int cfw_offline_present(customCfwContext *ctx) {
    const cfw_offline *off = &ctx->offline;
    uint8_t *fb = FW_DISPLAY_FB;
    if (!off->active || off->covered || fb == 0) return 0;
    int with_frame = off->opened_unlinked && OFFLINE_FRAME_SAVED == OFFLINE_SAVED_MAGIC;
    uint32_t *to = (uint32_t *)(void *)fb;
    for (uint32_t y = 0; y < PANEL_H; y++) {
        const uint32_t *from = offline_frame_row(y);
        for (uint32_t i = 0; i < OFFLINE_ROW_WORDS; i++)
            *to++ = with_frame ? (from[i] >> 1) & 0x77777777u : 0u;
    }
    if (off->stated && CFW_FONT20_ROOT != 0) {
        int32_t x0 = (int32_t)offline_window_offset(OFFLINE_WINDOW_X, OFFLINE_WINDOW_X_MAX);
        int32_t y0 = (int32_t)offline_window_offset(OFFLINE_WINDOW_Y, OFFLINE_WINDOW_Y_MAX);
        if (with_frame) offline_draw_pill(ctx, fb, x0, y0);
        else offline_draw_status(ctx, fb, x0, y0);
    }
    uint32_t desc[2] = {(uint32_t)(uintptr_t)fb, PANEL_BYTES};
    FW_FLUSH(desc);
    return 1;
}

CFW_CAVE static void cfw_set_clock_mode(uint32_t mode) {
    if (OFFLINE_CLOCK_MODE == mode) return;
    OFFLINE_CLOCK_MODE = mode;
    OFFLINE_SAVE_UNITS();
}

CFW_CAVE static void offline_repaint(cfw_offline *off) {
    void *sem = FW_DISPLAY_SEM;
    if (sem == 0 || !FW_SEM_TAKE(sem, 0)) return;
    off->repaint = 0u;
    if (FW_DISPLAY_QUEUE(0, 0, 0, 0, PANEL_W - 1u, PANEL_H - 1u) != 0) {
        off->repaint = 1u;
        FW_DISPLAY_SIGNAL();
    }
}

CFW_CAVE static void offline_close(cfw_offline *off) {
    if (off->closing || FW_SIDE() != OFFLINE_ROLE_MASTER) return;
    off->closing = OFFLINE_CLOSE_BOTH(OFFLINE_APP, 0, 0, 0) == 0;
}

CFW_CAVE __attribute__((used)) int offline_page_event(void *page, void *target, uint32_t code, void *param) {
    (void)page; (void)target; (void)param;
    customCfwContext *ctx = peekCustomCfwContext();
    if (ctx == 0) return 1;
    if (code == OFFLINE_PAGE_COVERED) {
        ctx->offline.covered = 1u;
    } else if (code == OFFLINE_PAGE_UNCOVERED) {
        ctx->offline.covered = 0u;
        ctx->offline.repaint = 1u;
    } else if (code == OFFLINE_PAGE_DOUBLE_TAP) {
        offline_close(&ctx->offline);
    }
    return 1;
}

CFW_CAVE static void offline_apply_state(cfw_offline *off, const uint8_t *state) {
    off->hour = state[1]; off->minute = state[2];
    off->battery = state[3]; off->connected = state[4];
    off->stated = 1u;
    off->repaint = 1u;
}

CFW_CAVE static void offline_read_state(uint8_t *state) {
    uint32_t calendar[10];
    OFFLINE_CALENDAR(calendar);
    int32_t battery = FW_SIDE() == OFFLINE_ROLE_MASTER ? OFFLINE_BATTERY : -1;
    state[0] = OFFLINE_STATE_TAG;
    state[1] = (uint8_t)calendar[6];
    state[2] = (uint8_t)calendar[7];
    state[3] = battery >= 0 && battery <= 100 ? (uint8_t)battery : (uint8_t)OFFLINE_BATTERY_UNKNOWN;
    state[4] = (OFFLINE_LINK_FLAGS & OFFLINE_LINK_PHONE) != 0u;
}

CFW_CAVE static void offline_open(customCfwContext *ctx, void *root) {
    void *screen = OFFLINE_OBJ_CREATE(root);
    OFFLINE_OBJ_SET_SIZE(screen, OFFLINE_WINDOW_W, OFFLINE_WINDOW_H);
    OFFLINE_OBJ_SET_POS(screen, 0, 0);
    OFFLINE_OBJ_REMOVE_FLAG(screen, OFFLINE_SCROLLABLE);
    OFFLINE_OBJ_BG_COLOR(screen, 0, 0);
    OFFLINE_OBJ_BG_OPACITY(screen, 255u, 0);
    OFFLINE_OBJ_BORDER_WIDTH(screen, 0, 0);
    OFFLINE_OBJ_RADIUS(screen, 0, 0);
    OFFLINE_PAGE[OFFLINE_PAGE_SCREEN] = screen;
    OFFLINE_PAGE[OFFLINE_PAGE_CALLBACK] = CFW_FN_ADDR(offline_page_event);

    cfw_offline *off = &ctx->offline;
    bzero((uint8_t *)off, sizeof(*off));
    uint8_t state[OFFLINE_STATE_BYTES];
    offline_read_state(state);
    offline_apply_state(off, state);
    off->opened_unlinked = !off->connected;
    off->label = OFFLINE_TEXT(OFFLINE_TEXT_KEY, OFFLINE_TEXT_ID(OFFLINE_TEXT_KEY));
    uint32_t seconds = OFFLINE_CLOSE_SECONDS();
    off->ticks_left = seconds == OFFLINE_CLOSE_NEVER ? 0u : (seconds ? seconds : 1u) * OFFLINE_TICKS_PER_SECOND;
    if (off->opened_unlinked) {
        ctx->direct_lease_deadline = 0;
        cfw_cache_lose(ctx);
    }
    ctx->direct_active = 0;
    lens_idle_end(ctx);
    off->active = 1u;
}

CFW_CAVE static void offline_share_state(cfw_offline *off) {
    uint8_t state[OFFLINE_STATE_BYTES];
    offline_read_state(state);
    if (state[4] && off->opened_unlinked) { offline_close(off); return; }
    int same = off->stated && off->hour == state[1] && off->minute == state[2] &&
               off->battery == state[3] && off->connected == state[4];
    if (same && off->shared) return;
    if (!same) offline_apply_state(off, state);
    off->shared = OFFLINE_REFRESH_BOTH(OFFLINE_APP, state, OFFLINE_STATE_BYTES, 0) == 0;
}

CFW_CAVE static void offline_tick(cfw_offline *off) {
    if (off->repaint && !off->covered) offline_repaint(off);
    if (FW_SIDE() != OFFLINE_ROLE_MASTER || off->covered) return;
    if (off->poll == 0u) {
        off->poll = OFFLINE_POLL_TICKS;
        offline_share_state(off);
    }
    off->poll--;
    if (off->ticks_left == 0u) return;
    if (off->ticks_left > 1u) off->ticks_left--;
    else offline_close(off);
}

CFW_CAVE __attribute__((used)) int offline_ui_event(uint32_t event, const uint8_t *data, uint32_t len, void *root) {
    customCfwContext *ctx = event == OFFLINE_EVENT_OPEN ? getCustomCfwContext() : peekCustomCfwContext();
    if (ctx == 0) return -1;
    cfw_offline *off = &ctx->offline;
    if (event == OFFLINE_EVENT_OPEN) {
        offline_open(ctx, root);
    } else if (!off->active) {
        return 0;
    } else if (event == OFFLINE_EVENT_MESSAGE) {
        if (data == 0 || len != OFFLINE_STATE_BYTES || data[0] != OFFLINE_STATE_TAG) return 0;
        if (FW_SIDE() != OFFLINE_ROLE_MASTER) offline_apply_state(off, data);
    } else if (event == OFFLINE_EVENT_TICK) {
        offline_tick(off);
    } else if (event == OFFLINE_EVENT_CLOSE) {
        off->active = 0u;
        ctx->lens.full = 1u;
    }
    return 0;
}

#if defined(__thumb__)
// external(Even G2 firmware): the handlers of apps 5, 6, 8, 11 and 48 are gone, and starting one would leave the panel lit and empty.
__attribute__((naked, used, section(".cave"))) void offline_start_gate(void) {
    __asm volatile(
        "cmp r0, #5\n"
        "beq 1f\n"
        "cmp r0, #6\n"
        "beq 1f\n"
        "cmp r0, #8\n"
        "beq 1f\n"
        "cmp r0, #11\n"
        "beq 1f\n"
        "cmp r0, #48\n"
        "beq 1f\n"
        "push {r3, r4, r5, r6, r7, lr}\n"
        "sub sp, #0x10\n"
        "movw r12, #0xa677\n"
        "movt r12, #0x0046\n"
        "bx r12\n"
        "1:\n"
        "movs r0, #0\n"
        "bx lr\n"
    );
}
#endif

#define OFFLINE_HOST_TEST
#define main shapes_main
#include "shapes_host_test.c"
#undef main

#define MASTER 1u
#define SLAVE 2u
#define KEEPSAKE (CFW_SHOW_FLAG_PRESENT | CFW_SHOW_FLAG_KEEPSAKE)

static void begin(uint32_t side) {
    fresh();
    g_side = side;
    g_saved = 0;
    __builtin_memset(g_upper, 0, sizeof g_upper); __builtin_memset(g_lower, 0, sizeof g_lower); __builtin_memset(g_panel, 0x55, sizeof g_panel);
    g_font[CFW_FONT_LINE_HEIGHT] = GLYPH_H;
    g_flushes = g_queues = g_queue_fail = g_shares = g_share_fail = g_closes = g_drawn_n = g_unknown_letter = 0;
    g_hour = 16; g_minute = 5; g_clock_mode = 0; g_close_seconds = 5; g_battery = 81; g_link_flags = 0;
    g_window_x = 32; g_window_y = 96;
    g_label = "Bluetooth getrennt";
}

static void show_circle(uint16_t request, uint8_t flags, int glide) {
    uint32_t ids[] = { 1 }, versions[] = { 1 };
    m_show(request, flags, 0);
    m_refs(ids, versions, 1);
    if (glide) m_glide(1, 100, 0, 4, LINEAR);
    CHECK(send(38) == 0 && reply_status() == CFW_CACHE_REPLY_APPLIED);
}

static void copied(void) { cfw_offline_settled(&g_ctx, g_container_shadow); }

static int saved_matches(const uint8_t *shadow) {
    for (uint32_t y = 0; y < PANEL_H; y++)
        if (__builtin_memcmp(offline_frame_row(y), shadow + y * PANEL_STRIDE, PANEL_STRIDE)) return 0;
    return g_saved == OFFLINE_SAVED_MAGIC;
}

static void test_keepsake(void) {
    begin(MASTER);
    put_circle(1, 1, 320, 420, 15);
    show_circle(1, CFW_SHOW_FLAG_PRESENT, 0); copied();
    CHECK(g_saved == 0);
    show_circle(2, KEEPSAKE, 0);
    CHECK(g_saved == 0);
    copied();
    CHECK(saved_matches(g_container_shadow));

    g_saved = 0;
    show_circle(3, KEEPSAKE, 1); copied();
    CHECK(g_saved == 0 && cfw_cache_peek(&g_ctx)->anim_active);
    for (int i = 0; i < 6; i++) { tick(); cfw_scene_render_if_due(&g_ctx, g_container_shadow); copied(); }
    CHECK(!cfw_cache_peek(&g_ctx)->anim_active && saved_matches(g_container_shadow));

    static uint8_t kept[IMAGE_BYTES];
    __builtin_memcpy(kept, g_container_shadow, sizeof kept);
    m_show(4, KEEPSAKE, 0); m_refs(0, 0, 0); CHECK(send(38) == 0); copied();
    CHECK(saved_matches(kept));
    show_circle(5, KEEPSAKE, 0);
    m_begin(6); g_msg[g_len++] = 0; g_msg[g_len++] = 0; CHECK(send(39) == 0);
    copied();
    CHECK(saved_matches(kept) && !cfw_cache_peek(&g_ctx)->keepsake);
    show_circle(7, KEEPSAKE, 0);
    cfw_scene_takeover(&g_ctx);
    __builtin_memset(g_container_shadow, 0x33, sizeof g_container_shadow);
    copied();
    CHECK(saved_matches(kept));
}

static void save_grid(void) {
    static uint8_t shadow[IMAGE_BYTES];
    for (uint32_t i = 0; i < sizeof shadow; i++) shadow[i] = (uint8_t)(0xf4u ^ (i * 7u));
    offline_save_frame(shadow);
    CHECK(saved_matches(shadow));
}

static int open_screen(void) { return offline_ui_event(OFFLINE_EVENT_OPEN, 0, 0, &g_screen); }
static int tick_screen(int n) {
    int r = 0;
    while (n--) r |= offline_ui_event(OFFLINE_EVENT_TICK, 0, 0, &g_screen);
    return r;
}

static void test_saved_frame_with_pill(void) {
    begin(MASTER);
    save_grid();
    g_ctx.direct_lease_deadline = 5000; g_ctx.direct_active = 1;
    CHECK(open_screen() == 0 && g_page[1] == &g_screen && g_page[6] == (void *)offline_page_event);
    CHECK(g_screen_w == 576 && g_screen_h == 288);
    CHECK(g_ctx.direct_lease_deadline == 0 && g_ctx.direct_active == 0 && g_ctx.cache_lost);
    CHECK(cfw_offline_present(&g_ctx) == 1 && g_flushes == 1);
    CHECK(g_drawn_n == 1 && !__builtin_strcmp(g_drawn[0].text, "16:05   Bluetooth getrennt"));
    int width = GLYPH_W * (int)__builtin_strlen(g_drawn[0].text);
    CHECK(g_drawn[0].x == 32 + (576 - width) / 2 && g_drawn[0].y == 96 + 288 - 8 - 36 + 8);
    int top = 96 + 288 - 8 - 36, left = g_drawn[0].x - 18, right = left + width + 36, dim = 1;
    for (int y = 0; y < (int)PANEL_H; y++) for (int x = 0; x < (int)PANEL_W; x++) {
        if (y >= top && y < top + 36 && x >= left && x < right) continue;
        const uint8_t *row = (const uint8_t *)offline_frame_row((uint32_t)y);
        uint8_t was = x & 1 ? row[x >> 1] & 15 : row[x >> 1] >> 4;
        if (pixel_at(g_panel, x, y) != was >> 1) dim = 0;
    }
    CHECK(dim);
    CHECK(pixel_at(g_panel, left + 20, top + 4) == 0 && pixel_at(g_panel, left + 60, top) == OFFLINE_EDGE_INK);

    g_saves = 0;
    cfw_set_clock_mode(0);
    CHECK(g_saves == 0);
    cfw_set_clock_mode(OFFLINE_CLOCK_12H); g_drawn_n = 0;
    CHECK(g_saves == 1 && g_clock_mode == 1);
    cfw_offline_present(&g_ctx);
    CHECK(!__builtin_strcmp(g_drawn[0].text, "4:05   Bluetooth getrennt"));
    g_ctx.offline.hour = 0; g_drawn_n = 0;
    cfw_offline_present(&g_ctx);
    CHECK(!__builtin_strncmp(g_drawn[0].text, "12:05 ", 6));
    g_label = "\xe8\x97\x8d\xe7\x89\x99"; g_unknown_letter = 1; g_drawn_n = 0;
    open_screen(); cfw_offline_present(&g_ctx);
    CHECK(!__builtin_strcmp(g_drawn[0].text, "4:05   Bluetooth disconnected"));
}

static void test_status_without_frame(void) {
    begin(MASTER);
    open_screen();
    CHECK(cfw_offline_present(&g_ctx) == 1 && g_drawn_n == 2);
    CHECK(!__builtin_strcmp(g_drawn[0].text, "16:05   81%") && !__builtin_strcmp(g_drawn[1].text, "Bluetooth getrennt"));
    CHECK(g_drawn[1].y == g_drawn[0].y + 32);

    begin(MASTER);
    save_grid();
    g_link_flags = 0x04; g_battery = -1; g_ctx.direct_lease_deadline = 5000;
    open_screen();
    CHECK(g_ctx.direct_lease_deadline == 5000);
    CHECK(cfw_offline_present(&g_ctx) == 1 && g_drawn_n == 1 && !__builtin_strcmp(g_drawn[0].text, "16:05"));
    CHECK(pixel_at(g_panel, 0, 0) == 0);
}

static void test_ticks(void) {
    begin(MASTER);
    open_screen();
    tick_screen(1);
    CHECK(g_shares == 1 && g_queues == 1 && g_shared[1] == 16 && g_shared[2] == 5 && g_shared[3] == 81 && g_shared[4] == 0);
    tick_screen(40);
    CHECK(g_shares == 1 && g_queues == 1);
    g_minute = 6; tick_screen(17);
    CHECK(g_shares == 2 && g_queues == 2 && g_ctx.offline.minute == 6);
    g_share_fail = -1; g_minute = 7; tick_screen(34);
    CHECK(g_shares >= 3 && g_ctx.offline.minute == 7);
    g_share_fail = 0; int shares = g_shares; tick_screen(34);
    CHECK(g_shares == shares + 1);
    g_gate_busy = 1; int queues = g_queues; g_minute = 8; tick_screen(17);
    CHECK(g_queues == queues && g_ctx.offline.repaint);
    g_gate_busy = 0; tick_screen(1);
    CHECK(g_queues == queues + 1 && !g_ctx.offline.repaint);
    g_queue_fail = -1; g_ctx.offline.repaint = 1; int signals = g_gate_signals; tick_screen(1);
    CHECK(g_ctx.offline.repaint && g_gate_signals == signals + 1);
    g_queue_fail = 0;
    CHECK(g_closes == 0);
    tick_screen(5 * 65);
    CHECK(g_closes == 1);

    begin(MASTER);
    g_close_seconds = OFFLINE_CLOSE_NEVER; open_screen(); tick_screen(20000);
    CHECK(g_closes == 0);
    g_link_flags = 0x0c; tick_screen(17);
    CHECK(g_closes == 1);
    tick_screen(100);
    CHECK(g_closes == 1);
}

static void test_page_events(void) {
    begin(MASTER);
    open_screen();
    CHECK(offline_page_event(0, 0, OFFLINE_PAGE_COVERED, 0) == 1);
    CHECK(cfw_offline_present(&g_ctx) == 0);
    tick_screen(1000);
    CHECK(g_closes == 0 && g_queues == 0);
    offline_page_event(0, 0, OFFLINE_PAGE_UNCOVERED, 0); tick_screen(1);
    CHECK(cfw_offline_present(&g_ctx) == 1 && g_queues == 1);
    offline_page_event(0, 0, 0x0a, 0);
    CHECK(g_closes == 0);
    offline_page_event(0, 0, OFFLINE_PAGE_DOUBLE_TAP, 0);
    CHECK(g_closes == 1);
    CHECK(offline_ui_event(OFFLINE_EVENT_CLOSE, 0, 0, 0) == 0 && g_ctx.lens.full == 1);
    CHECK(cfw_offline_present(&g_ctx) == 0);
    tick_screen(100);
    CHECK(g_closes == 1);
}

static void test_other_lens(void) {
    begin(SLAVE);
    open_screen();
    CHECK(g_ctx.offline.battery == OFFLINE_BATTERY_UNKNOWN);
    tick_screen(1000);
    CHECK(g_shares == 0 && g_closes == 0);
    uint8_t state[] = { OFFLINE_STATE_TAG, 9, 30, 44, 0 };
    offline_ui_event(OFFLINE_EVENT_MESSAGE, state, sizeof state, 0);
    CHECK(g_ctx.offline.hour == 9 && g_ctx.offline.minute == 30 && g_ctx.offline.battery == 44 && g_ctx.offline.repaint);
    state[0] = 1; state[1] = 10;
    offline_ui_event(OFFLINE_EVENT_MESSAGE, state, sizeof state, 0);
    offline_ui_event(OFFLINE_EVENT_MESSAGE, state, 3, 0);
    CHECK(g_ctx.offline.hour == 9);
    offline_page_event(0, 0, OFFLINE_PAGE_DOUBLE_TAP, 0);
    CHECK(g_closes == 0);
}

int main(void) {
    test_keepsake();
    test_saved_frame_with_pill();
    test_status_without_frame();
    test_ticks();
    test_page_events();
    test_other_lens();
    printf("%s offline screen (%d failures)\n", g_fail ? "FAILED" : "OK", g_fail);
    return g_fail ? 1 : 0;
}

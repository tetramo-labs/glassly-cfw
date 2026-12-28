#include "host_stock.h"
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

static uint16_t request_id;

static void w16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void w32(uint8_t *p, uint32_t v) { w16(p, v & 0xFFFFu); w16(p + 2, v >> 16); }

static host_reply *last(void) { assert(host.reply_count); return &host.replies[host.reply_count - 1]; }

static host_reply *command(uint32_t key, const uint8_t *payload, uint32_t len)
{
    unsigned before = host.reply_count;
    assert(glassly_command(GLASSLY_CMD, key, payload, len) == 1);
    host_run_ui();
    assert(host.reply_count > before);
    return &host.replies[before];
}

static nimo_session *session(void) { return NIMO_RAM->session; }

static host_reply *scene(uint8_t *msg, uint32_t len)
{
    if (msg[0] >= 37 && msg[0] <= 41 && len >= 5 && session()) {
        w16(msg + 1, session()->scene.core.cache_epoch);
        w16(msg + 3, ++request_id);
    }
    host_reply *r = command(KEY_SCENE, msg, len);
    assert(r->key == KEY_SCENE);
    return r;
}

static unsigned cache_status(const host_reply *r)
{
    assert(r->data[0] == STATUS_OK && r->len >= 11);
    return r->data[4];
}

static unsigned pixel(const uint8_t *fb, unsigned x, unsigned y)
{
    uint8_t b = fb[y * NIMO_PANEL_STRIDE + x / 2];
    return x & 1u ? b & 15u : b >> 4;
}

static void acquire(void)
{
    host_reply *r = command(KEY_ACQUIRE, 0, 0);
    assert(r->key == KEY_ACQUIRE && r->len == 4 && r->data[0] == STATUS_OK && r->data[1] == 0);
    assert(NIMO_RAM->owned == 1 && session() && host.timer_live);
    assert(NIMO_RAM->pinned && nimo_host_fb_front == nimo_host_fb_back && nimo_host_fb_back == NIMO_RAM->back);
    assert(session()->shadow == nimo_host_fb[NIMO_RAM->back ^ 1u]);
}

static void release(void)
{
    host_reply *r = command(KEY_RELEASE, 0, 0);
    assert(r->key == KEY_RELEASE && r->len == 1 && r->data[0] == STATUS_OK);
    assert(!NIMO_RAM->owned && !session() && !host.timer_live && host.allocations == 0 && host.heap_used == 0);
    assert(!NIMO_RAM->pinned && nimo_host_fb_front == NIMO_RAM->front && host.lock_depth == 0);
}

static void reset_scene(void)
{
    uint8_t m[6] = { 41, 0, 0, 0, 0, 0 };
    assert(cache_status(scene(m, sizeof m)) == 0);
}

static void put_rect(uint32_t id, int x, int y, int w, int h, unsigned color)
{
    uint8_t m[34] = { 37 };
    m[5] = 1;
    w32(m + 6, id);
    w32(m + 10, 1);
    m[14] = 3; m[15] = 1; m[16] = (uint8_t)color; m[17] = 0;
    w16(m + 18, (unsigned)x); w16(m + 20, (unsigned)y); w16(m + 22, (unsigned)w); w16(m + 24, (unsigned)h);
    assert(cache_status(scene(m, sizeof m)) == 0);
}

static host_reply *show(const uint32_t *ids, unsigned count, uint8_t lens_bits)
{
    uint8_t m[64] = { 38 };
    m[5] = (uint8_t)(0x05u | lens_bits);
    m[6] = 0; m[7] = 0;
    w16(m + 8, count);
    for (unsigned i = 0; i < count; i++) { w32(m + 10 + 8 * i, ids[i]); w32(m + 14 + 8 * i, 1); }
    host_reply *r = scene(m, 10 + 8 * count);
    assert(cache_status(r) == 0);
    return r;
}

static void expect_flush(unsigned index, uint32_t row0, uint32_t nrows)
{
    assert(index < host.flush_count);
    if (host.flushes[index].row0 != row0 || host.flushes[index].nrows != nrows) {
        fprintf(stderr, "flush %u: rows %u+%u, expected %u+%u\n", index, host.flushes[index].row0,
                host.flushes[index].nrows, row0, nrows);
        assert(0);
    }
}

static void expect_rows(unsigned index, uint32_t lo, uint32_t hi)
{
    assert(index < host.flush_count);
    uint32_t a = host.flushes[index].row0, b = a + host.flushes[index].nrows;
    if (a > lo || b < hi || a + 4 < lo || b > hi + 4) {
        fprintf(stderr, "flush %u: rows %u..%u, expected about %u..%u\n", index, a, b, lo, hi);
        assert(0);
    }
}

static int panel_matches_shadow(void)
{
    return memcmp(host.panel, session()->shadow, NIMO_FRAME_BYTES) == 0;
}

static uint32_t reference_crc(const uint8_t *p, size_t n)
{
    uint32_t table[256];
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        table[i] = c;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}

static void test_plain_commands(void)
{
    host_reset(1);
    host_reply *r = command(KEY_IDENTITY, 0, 0);
    assert(r->data[0] == STATUS_OK && r->len < 500);
    printf("IDENTITY %.*s\n", (int)r->len - 1, (const char *)r->data + 1);
    r = command(KEY_STATUS, 0, 0);
    assert(r->data[0] == STATUS_OK && r->len < 500);
    printf("STATUS %.*s\n", (int)r->len - 1, (const char *)r->data + 1);
    uint8_t echo[3] = { 1, 2, 3 };
    r = command(KEY_ECHO, echo, 3);
    assert(r->len == 4 && r->data[0] == 0 && !memcmp(r->data + 1, echo, 3));
    static uint8_t chunk[1200];
    for (unsigned i = 0; i < sizeof chunk; i++) chunk[i] = (uint8_t)(i * 7u + 3u);
    r = command(KEY_CHECKSUM, chunk, sizeof chunk);
    assert(r->len == 9 && r->data[0] == 0);
    uint32_t len = r->data[1] | r->data[2] << 8 | r->data[3] << 16 | (uint32_t)r->data[4] << 24;
    uint32_t crc = r->data[5] | r->data[6] << 8 | r->data[7] << 16 | (uint32_t)r->data[8] << 24;
    assert(len == sizeof chunk && crc == reference_crc(chunk, sizeof chunk));
    printf("CHECKSUM 1200 %08x\n", crc);
    r = command(0x7F, 0, 0);
    assert(r->len == 1 && r->data[0] == STATUS_UNSUPPORTED);
    assert(glassly_command(0x05, 1, 0, 0) == 0);
    uint8_t level[1] = { 33 };
    r = command(KEY_BRIGHTNESS, level, 1);
    assert(r->len == 1 && r->data[0] == STATUS_INVALID && host.brightness_calls == 0);
    level[0] = 16;
    r = command(KEY_BRIGHTNESS, level, 1);
    assert(r->len == 2 && r->data[0] == STATUS_OK && host.brightness == 16);
    assert(NIMO_RAM->brightness == 16 && NIMO_RAM->brightness_set);
    uint8_t bad[2] = { 1, 2 };
    assert(command(KEY_BRIGHTNESS, bad, 2)->data[0] == STATUS_INVALID);
    assert(host.allocations == 0 && NIMO_RAM->magic == NIMO_RAM_MAGIC);
    printf("plain commands: identity, echo, 1200-byte checksum, brightness, unsupported passed\n");
}

static void test_not_owned(void)
{
    host_reset(1);
    uint8_t m[6] = { 41, 0, 0, 0, 0, 0 };
    host_reply *r = scene(m, sizeof m);
    assert(r->len == 1 && r->data[0] == STATUS_NOT_OWNED && host.allocations == 0 && NIMO_RAM->jobs == 0);
    r = command(KEY_RELEASE, 0, 0);
    assert(r->data[0] == STATUS_OK && host.repaints == 1 && host.invalidates == 1);
    static uint8_t big[NIMO_MAX_PAYLOAD + 1];
    big[0] = 41;
    r = command(KEY_SCENE, big, sizeof big);
    assert(r->len == 1 && r->data[0] == STATUS_TOO_LARGE && host.allocations == 0);
    assert(command(KEY_SCENE, big, 0)->data[0] == STATUS_INVALID);
    printf("not owned: scene refused, release harmless, oversize and empty refused\n");
}

static void test_lifecycle(int left)
{
    host_reset(left);
    request_id = 0;
    acquire();
    expect_flush(0, 0, NIMO_PANEL_H);
    for (unsigned i = 0; i < NIMO_FRAME_BYTES; i++) assert(host.panel[i] == 0);
    assert(nimo_host_lit == 0 && NIMO_RAM->dark == 1 && host.cancels == 1);
    assert(session()->eye == (left ? 1 : 2) && session()->scene.core.eye == session()->eye);
    host_reply *r = command(KEY_IDENTITY, 0, 0);
    assert(strstr((const char *)r->data + 1, "\"owned\":1") && strstr((const char *)r->data + 1, left ? "\"eye\":\"left\"" : "\"eye\":\"right\""));

    reset_scene();
    put_rect(1, 5, 5, 10, 5, 7);
    assert(host.flush_count == 1);
    uint32_t one[1] = { 1 };
    unsigned replies = host.reply_count;
    show(one, 1, 0);
    expect_flush(1, 0, NIMO_PANEL_H);
    assert(pixel(host.panel, 6, 6) == 7 && pixel(host.panel, 4, 6) == 0 && panel_matches_shadow());
    assert(host.reply_count == replies + 2 && last()->key == KEY_SETTLED && last()->len == 3);
    assert((last()->data[1] | last()->data[2] << 8) == request_id);

    uint8_t g[24] = { 38 };
    g[5] = 7;
    g[10] = 4; w32(g + 11, 1); w16(g + 15, 100); w16(g + 17, 0); g[19] = 10;
    g[20] = 0; g[21] = 0; g[22] = 255; g[23] = 255;
    assert(cache_status(scene(g, sizeof g)) == 0 && session()->scene.timer_armed);
    unsigned flushes = host.flush_count;
    for (int i = 0; i < 40 && session()->scene.timer_armed; i++) {
        host.now += NIMO_PUMP_MS;
        nimo_host_lit = 0;
        host_timer_tick();
        assert(nimo_host_lit == 1);
    }
    assert(!session()->scene.timer_armed && host.flush_count > flushes);
    for (unsigned i = flushes; i < host.flush_count; i++) expect_rows(i, 5, 10);
    assert(pixel(host.panel, 106, 6) == 7 && pixel(host.panel, 6, 6) == 0 && panel_matches_shadow());
    assert(last()->key == KEY_SETTLED);

    uint8_t raw[22] = { 36, 1, 3, 1, 15, 0 };
    w16(raw + 6, 300); w16(raw + 8, 200); w16(raw + 10, 4); w16(raw + 12, 4);
    flushes = host.flush_count;
    r = scene(raw, sizeof raw);
    assert(r->len == 1 && r->data[0] == STATUS_OK);
    expect_flush(flushes, 0, NIMO_PANEL_H);
    assert(pixel(host.panel, 301, 201) == 15);

    uint8_t junk[3] = { 99, 1, 2 };
    flushes = host.flush_count;
    r = scene(junk, sizeof junk);
    assert(r->len == 1 && r->data[0] == STATUS_INVALID && host.flush_count == flushes);

    uint16_t epoch = session()->scene.core.cache_epoch;
    release();
    assert(host.repaints == 1 && host.invalidates == 1 && NIMO_RAM->epoch == epoch);
    acquire();
    assert(session()->scene.core.cache_epoch == (uint16_t)(epoch + 1u));
    release();
    printf("lifecycle (%s arm): acquire, reset, put, show, glide via pump, settled, mode 36, release, epoch advance passed\n",
           left ? "left" : "right");
}

static void test_show_eye(int left)
{
    host_reset(left);
    request_id = 0;
    acquire();
    reset_scene();
    put_rect(1, 10, 5, 20, 5, 9);
    put_rect(2, 10, 50, 20, 10, 12);
    uint32_t one[1] = { 1 }, two[1] = { 2 };
    uint8_t mine = left ? 0x10 : 0x20, other = left ? 0x20 : 0x10;
    show(one, 1, mine);
    expect_flush(1, 0, NIMO_PANEL_H);
    unsigned flushes = host.flush_count, deferred = NIMO_RAM->presents_deferred;
    show(two, 1, other);
    assert(host.flush_count == flushes && NIMO_RAM->presents_deferred == deferred + 1);
    host.now += NIMO_PUMP_MS;
    host_timer_tick();
    assert(host.flush_count == flushes);
    assert(pixel(host.panel, 12, 6) == 9 && pixel(host.panel, 12, 52) == 0);
    show(one, 1, mine);
    expect_rows(flushes, 5, 60);
    assert(pixel(host.panel, 12, 6) == 9 && pixel(host.panel, 12, 52) == 0 && panel_matches_shadow());
    show(two, 1, 0);
    expect_rows(flushes + 1, 5, 60);
    assert(pixel(host.panel, 12, 6) == 0 && pixel(host.panel, 12, 52) == 12 && panel_matches_shadow());
    host.flush_rc = 1;
    show(one, 1, mine);
    assert(NIMO_RAM->flush_errors == 1);
    host.flush_rc = 0;
    put_rect(3, 200, 100, 4, 4, 3);
    uint32_t both[2] = { 1, 3 };
    flushes = host.flush_count;
    show(both, 2, 0);
    expect_rows(flushes, 5, 104);
    assert(panel_matches_shadow());
    release();
    printf("show eye bits (%s arm): other-eye SHOW deferred, union sent on this eye, refused flush retried passed\n",
           left ? "left" : "right");
}

static void test_eye_objects(int left)
{
    host_reset(left);
    request_id = 0;
    acquire();
    reset_scene();
    put_rect(0x80000001u, 40, 100, 10, 10, 5);
    put_rect(0xC0000002u, 60, 120, 10, 10, 6);
    put_rect(7, 80, 140, 10, 10, 4);
    uint32_t ids[3] = { 0x80000001u, 0xC0000002u, 7 };
    show(ids, 3, 0);
    expect_flush(1, 0, NIMO_PANEL_H);
    assert(pixel(host.panel, 42, 102) == (left ? 5u : 0u));
    assert(pixel(host.panel, 62, 122) == (left ? 0u : 6u));
    assert(pixel(host.panel, 82, 142) == 4 && panel_matches_shadow());
    uint32_t tagged[2] = { 0x80000001u, 0xC0000002u };
    unsigned flushes = host.flush_count;
    show(tagged, 2, 0);
    expect_rows(flushes, 140, 150);
    assert(pixel(host.panel, 82, 142) == 0 && pixel(host.panel, 42, 102) == (left ? 5u : 0u) && panel_matches_shadow());
    release();
    printf("eye objects (%s arm): only this eye's tagged objects drawn passed\n", left ? "left" : "right");
}

static void test_queue_and_memory(void)
{
    host_reset(1);
    request_id = 0;
    host.queue_fail = 1;
    host_reply *r = command(KEY_ACQUIRE, 0, 0);
    assert(r->data[0] == STATUS_BUSY && !NIMO_RAM->owned);
    host.queue_fail = 0;
    acquire();
    reset_scene();
    host.queue_fail = 1;
    uint8_t m[6] = { 41, 0, 0, 0, 0, 0 };
    unsigned live = host.allocations;
    r = command(KEY_SCENE, m, sizeof m);
    assert(r->data[0] == STATUS_BUSY && host.allocations == live && NIMO_RAM->jobs == 0);
    host.queue_fail = 0;
    unsigned before = host.reply_count;
    for (unsigned i = 0; i < NIMO_MAX_JOBS; i++) assert(glassly_command(GLASSLY_CMD, KEY_SCENE, m, sizeof m) == 1);
    assert(host.reply_count == before && NIMO_RAM->jobs == NIMO_MAX_JOBS);
    assert(glassly_command(GLASSLY_CMD, KEY_SCENE, m, sizeof m) == 1);
    assert(host.reply_count == before + 1 && last()->data[0] == STATUS_BUSY);
    assert(host_run_ui() == NIMO_MAX_JOBS && NIMO_RAM->jobs == 0 && host.reply_count == before + 1 + NIMO_MAX_JOBS);
    release();
    host.heap_capacity = sizeof(nimo_session) + NIMO_JOB_HEADROOM + 4096;
    acquire();
    uint8_t reset[6] = { 41, 0, 0, 0, 0, 0 };
    r = scene(reset, sizeof reset);
    assert(cache_status(r) == 3 && session()->scene.denied_allocations);
    release();
    host.heap_capacity = 400u * 1024u;
    for (unsigned fail = 1; fail <= 1; fail++) {
        host.alloc_attempts = 0;
        host.alloc_fail_at = fail;
        r = command(KEY_ACQUIRE, 0, 0);
        assert(r->data[0] == STATUS_NO_MEMORY && !NIMO_RAM->owned && !session() && host.allocations == 0);
        assert(!NIMO_RAM->pinned && nimo_host_fb_front == NIMO_RAM->front);
    }
    host.alloc_fail_at = 0;
    host.heap_capacity = sizeof(nimo_session) + NIMO_JOB_HEADROOM - 1;
    assert(command(KEY_ACQUIRE, 0, 0)->data[0] == STATUS_NO_MEMORY && host.allocations == 0);
    assert(!NIMO_RAM->owned && !NIMO_RAM->pinned && nimo_host_fb_front == NIMO_RAM->front);
    host.heap_capacity = 400u * 1024u;
    nimo_host_fb_back = 2;
    assert(command(KEY_ACQUIRE, 0, 0)->data[0] == STATUS_INVALID && !NIMO_RAM->owned && host.allocations == 0);
    assert(nimo_host_fb_back == 2 && nimo_host_fb_front == 0 && !NIMO_RAM->pinned);
    nimo_host_fb_back = 1;
    printf("queue and memory: busy queue, job limit, store headroom, acquire allocation failures passed\n");
}

static void test_borrowed_canvas(int flipped)
{
    host_reset(1);
    nimo_host_fb_front = flipped ? 0 : 1;
    nimo_host_fb_back = 1;
    acquire();
    uint8_t back = NIMO_RAM->back;
    assert(back == 1 && NIMO_RAM->front == (flipped ? 0 : 1) && session()->shadow == nimo_host_fb[0]);
    for (unsigned i = 0; i < NIMO_FRAME_BYTES; i++) assert(nimo_host_fb[0][i] == 0 && host.panel[i] == 0);
    reset_scene();
    put_rect(1, 10, 10, 40, 30, 9);
    uint32_t ids[1] = { 1 };
    show(ids, 1, 0);
    assert(pixel(nimo_host_fb[0], 12, 12) == 9 && panel_matches_shadow());
    memset(nimo_host_fb[1], 0x77, NIMO_FRAME_BYTES);
    host.now += 10;
    host_timer_tick();
    assert(pixel(nimo_host_fb[0], 12, 12) == 9 && pixel(nimo_host_fb[0], 100, 100) == 0 && NIMO_RAM->repins == 0);
    host_reply *r = command(KEY_CANVAS, 0, 0);
    uint32_t crc = reference_crc(nimo_host_fb[0], NIMO_FRAME_BYTES);
    assert(r->key == KEY_CANVAS && r->len == 6 && r->data[0] == STATUS_OK && r->data[5] == 1);
    assert(((uint32_t)r->data[1] | (uint32_t)r->data[2] << 8 | (uint32_t)r->data[3] << 16 |
            (uint32_t)r->data[4] << 24) == crc);
    unsigned flushes = host.flush_count;
    nimo_host_fb_front = 1;
    nimo_host_fb_back = 0;
    host.now += 10;
    host_timer_tick();
    assert(nimo_host_fb_front == back && nimo_host_fb_back == back && NIMO_RAM->repins == 1);
    assert(host.flush_count == flushes + 1);
    expect_flush(flushes, 0, NIMO_PANEL_H);
    release();
    assert(memcmp(nimo_host_fb[0], nimo_host_fb[1], NIMO_FRAME_BYTES) == 0 && nimo_host_fb[0][0] == 0x77);
    assert(nimo_host_fb_back == 1 && nimo_host_fb_front == (flipped ? 0 : 1));
    r = command(KEY_CANVAS, 0, 0);
    assert(r->len == 6 && r->data[0] == STATUS_NOT_OWNED);
    printf("borrowed canvas (%s): pin, stock writes elsewhere, checksum, repin, unpin passed\n",
           flipped ? "flipped" : "unflipped");
}

static void test_input_and_brightness(void)
{
    host_reset(1);
    static const uint8_t tap[8] = { 1, 1, 3, 0, 9, 0, 0, 0 };
    assert(glassly_input(0x88, tap, sizeof tap) == 0 && host.reply_count == 0);
    acquire();
    unsigned before = host.reply_count;
    assert(glassly_input(0x88, tap, sizeof tap) == 1);
    host_reply *r = &host.replies[before];
    assert(host.reply_count == before + 1 && r->key == KEY_INPUT && r->len == 3 + sizeof tap);
    assert(r->data[0] == STATUS_OK && r->data[1] == 0x88 && r->data[2] == 8 && !memcmp(r->data + 3, tap, 8));
    assert(glassly_input(0x99, 0, 0) == 1 && last()->len == 3 && last()->data[2] == 0);
    static uint8_t big[300];
    assert(glassly_input(0x98, big, sizeof big) == 1 && last()->len == 3 + NIMO_INPUT_BYTES && last()->data[2] == 255);
    host.master = 0;
    before = host.reply_count;
    assert(glassly_input(0x88, tap, sizeof tap) == 0 && host.reply_count == before);
    host.master = 1;
    assert(NIMO_RAM->inputs == 4);
    static const uint8_t step[16] = { 9 };
    assert(glassly_input(NIMO_MSG_AUTO_BRIGHTNESS, step, sizeof step) == 0);
    uint8_t level[1] = { 3 };
    assert(command(KEY_BRIGHTNESS, level, 1)->data[0] == STATUS_OK && nimo_host_panel_brightness == 3);
    before = host.reply_count;
    uint32_t skips = NIMO_RAM->gate_skips;
    assert(glassly_input(NIMO_MSG_AUTO_BRIGHTNESS, step, sizeof step) == 1 && host.reply_count == before);
    assert(NIMO_RAM->gate_skips == skips + 1 && NIMO_RAM->inputs == 4);
    unsigned calls = host.brightness_calls;
    release();
    assert(host.brightness_calls == calls + 1 && nimo_host_panel_brightness == 20 && NIMO_RAM->brightness == 3);
    acquire();
    calls = host.brightness_calls;
    release();
    assert(host.brightness_calls == calls);
    assert(command(KEY_BRIGHTNESS, level, 1)->data[0] == STATUS_OK);
    acquire();
    release();
    assert(nimo_host_panel_brightness == 3);
    printf("input forwarding (master keeps, slave hands on) and brightness restore passed\n");
}

static void test_slave_and_draw(void)
{
    host_reset(0);
    host.master = 0;
    assert(glassly_command(GLASSLY_CMD, KEY_ACQUIRE, 0, 0) == 1);
    host_run_ui();
    assert(host.reply_count == 0 && NIMO_RAM->owned && session());
    assert(glassly_command(GLASSLY_CMD, KEY_RELEASE, 0, 0) == 1);
    host_run_ui();
    assert(!NIMO_RAM->owned && host.allocations == 0);
    host.master = 1;
    uint8_t pattern[1] = { 1 };
    host_reply *r = command(KEY_DRAW_TEST, pattern, 1);
    assert(r->key == KEY_DRAW_TEST && r->len == 3 && r->data[0] == STATUS_OK && r->data[2] == 0);
    expect_flush(host.flush_count - 1, 0, NIMO_PANEL_H);
    assert(pixel(host.panel, 100, 1) == 15 && pixel(host.panel, 500, 140) == 15 && host.allocations == 0);
    printf("slave arm runs silently; draw test passed\n");
}

static const char *status_text(void)
{
    static char text[640];
    host_reply *r = command(KEY_STATUS, 0, 0);
    assert(r->data[0] == STATUS_OK && r->len < 560 && r->len < sizeof text);
    memcpy(text, r->data + 1, r->len - 1);
    text[r->len - 1] = 0;
    return text;
}

static void expect_text(const char *text, const char *part)
{
    if (!strstr(text, part)) {
        fprintf(stderr, "missing %s in %s\n", part, text);
        assert(0);
    }
}

static void test_breadcrumbs(void)
{
    host_reset(1);
    const char *text = status_text();
    expect_text(text, "\"boot\":1,\"last_crash\":null");
    acquire();
    uint8_t raw[22] = { 36, 1, 3, 1, 15, 0 };
    w16(raw + 6, 300); w16(raw + 8, 200); w16(raw + 10, 4); w16(raw + 12, 4);
    unsigned criticals = host.criticals;
    assert(command(KEY_SCENE, raw, sizeof raw)->data[0] == STATUS_OK && host.criticals == criticals + 2);
    assert(host.critical == 0 && NIMO_RAM->jobs == 0);
    uint32_t seq = NIMO_RAM->commands + 1;
    jmp_buf reset;
    host.reset_in_flush = &reset;
    if (!setjmp(reset)) {
        glassly_command(GLASSLY_CMD, KEY_SCENE, raw, sizeof raw);
        host_run_ui();
        assert(0 && "no present");
    }
    host_reboot(1);
    text = status_text();
    char want[200];
    snprintf(want, sizeof want, "\"boot\":2,\"last_crash\":{\"lane\":\"ui\",\"stage\":\"present\",\"seq\":%u,"
             "\"key\":32,\"mode\":36,\"len\":22,\"open\":2}", seq);
    expect_text(text, want);
    printf("BREADCRUMBS %s\n", text);
    host_reboot(1);
    expect_text(status_text(), "\"boot\":3,\"last_crash\":null");
    host.reset_in_flush = &reset;
    if (!setjmp(reset)) {
        uint8_t pattern[1] = { 2 };
        glassly_command(GLASSLY_CMD, KEY_DRAW_TEST, pattern, 1);
        host_run_ui();
        assert(0);
    }
    host_reboot(1);
    text = status_text();
    expect_text(text, "\"last_crash\":{\"lane\":\"ui\",\"stage\":\"present\"");
    expect_text(text, "\"key\":16,\"mode\":0,\"len\":1,\"open\":2}");
    for (uint32_t *p = &NIMO_RAM->commands; p <= &NIMO_RAM->pump_ticks; p++) *p = 0xFFFFFFFFu;
    NIMO_RAM->commands = 0xFFFFFFFEu;
    NIMO_RAM->gate_skips = 0xFFFFFFFFu;
    NIMO_RAM->repins = 0xFFFFFFFFu;
    NIMO_RAM->inputs = 0xFFFFFFFFu;
    NIMO_RAM->crumbs = 2;
    NIMO_RAM->boot = 0xFFFFFFFFu;
    NIMO_RAM->last[NIMO_LANE_UI].stage = NIMO_STAGE_DONE;
    NIMO_RAM->last[NIMO_LANE_PUMP].stage = NIMO_STAGE_DONE;
    NIMO_RAM->last[NIMO_LANE_ROUTER] = (nimo_crumb){ 0xFFFFFFFFu, 0xFFFFFFFFu, NIMO_STAGE_DISPATCH, 255, 255, 0 };
    host.heap_capacity = 0xFFFFFFFFu;
    nimo_host_panel_brightness = 0xFFFFu;
    text = status_text();
    expect_text(text, "\"lane\":\"router\",\"stage\":\"dispatch\",\"seq\":4294967295");
    assert(strlen(text) + 1 < 560 && text[strlen(text) - 1] == '}');
    printf("breadcrumbs: power-on noise ignored, reset mid-present reported, clean boot null, widest status %zu B passed\n",
           strlen(text) + 1);
}

static size_t load(const char *dir, const char *name, uint8_t *out, size_t cap)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb");
    assert(f);
    size_t n = fread(out, 1, cap, f);
    assert(n > 0 && n < cap && feof(f));
    fclose(f);
    return n;
}

static host_reply *replay_status(const char *dir, const char *name, unsigned status)
{
    static uint8_t data[NIMO_MAX_PAYLOAD];
    size_t n = load(dir, name, data, sizeof data);
    host_reply *r = command(KEY_SCENE, data, (uint32_t)n);
    assert(r->key == KEY_SCENE && r->data[0] == status);
    if (r->len > 1) assert(r->len >= 11 && r->data[4] == 0);
    printf("REPLY %s %s ", NIMO_IS_LEFT ? "left" : "right", name);
    for (unsigned i = 0; i < r->len; i++) printf("%02x", r->data[i]);
    printf("\n");
    return r;
}

static host_reply *replay(const char *dir, const char *name) { return replay_status(dir, name, STATUS_OK); }

static void pump_until_settled(void)
{
    for (int i = 0; i < 1000 && session()->scene.timer_armed; i++) {
        host.now += NIMO_PUMP_MS;
        host_timer_tick();
    }
    assert(!session()->scene.timer_armed);
}

static void test_demo_scenes(const char *dir, int left)
{
    host_reset(left);
    acquire();
    unsigned before = host.flush_count;
    replay(dir, "demo-geometry.bin");
    expect_flush(before, 0, NIMO_PANEL_H);
    assert(pixel(host.panel, 3, 140) == 15 && pixel(host.panel, 70, 140) == 2 && pixel(host.panel, 270, 30) == 15);
    assert(panel_matches_shadow());
    replay(dir, "scene-retained.bin");
    assert(pixel(host.panel, 270, 100) == 11 && pixel(host.panel, 9, 140) == 15);
    unsigned settled = NIMO_RAM->settled_sent;
    pump_until_settled();
    assert(NIMO_RAM->settled_sent == settled + 1 && last()->key == KEY_SETTLED && (last()->data[1] | last()->data[2] << 8) == 3);
    assert(pixel(host.panel, 460, 60) == 15 && pixel(host.panel, 60, 60) == 0 && panel_matches_shadow());
    replay(dir, "scene-eyes.bin");
    assert(pixel(host.panel, 80, 210) == (left ? 15u : 0u) && pixel(host.panel, NIMO_PANEL_W - 85, 210) == (left ? 0u : 15u));
    assert(panel_matches_shadow());
    unsigned flushes = host.flush_count;
    replay(dir, "scene-show-right.bin");
    if (left) assert(host.flush_count == flushes && pixel(host.panel, 9, 140) == 15);
    else assert(pixel(host.panel, 9, 140) == 0 && pixel(host.panel, 270, 100) == 11 && panel_matches_shadow());
    flushes = host.flush_count;
    replay(dir, "scene-show-left.bin");
    if (left) assert(pixel(host.panel, 9, 140) == 15 && pixel(host.panel, 270, 100) == 0 && panel_matches_shadow());
    else assert(host.flush_count == flushes && pixel(host.panel, 270, 100) == 11 && pixel(host.panel, 9, 140) == 0);
    replay(dir, "scene-show-both.bin");
    assert(pixel(host.panel, 9, 140) == 15 && pixel(host.panel, 270, 100) == 11 && panel_matches_shadow());
    replay(dir, "scene-text.bin");
    unsigned ink = 0;
    for (unsigned y = 32; y < 50; y++)
        for (unsigned x = 22; x < 300; x++) ink += pixel(host.panel, x, y) != 0;
    assert(ink > 100 && pixel(host.panel, 270, 150) == 0 && pixel(host.panel, 300, 20) == 15 && panel_matches_shadow());
    unsigned rows = host.flush_count;
    replay(dir, "text-line.bin");
    assert(host.flush_count == rows + 1 && host.flushes[rows].row0 >= 200 &&
           host.flushes[rows].row0 + host.flushes[rows].nrows <= 218 && panel_matches_shadow());
    replay_status(dir, "text-refused.bin", STATUS_INVALID);
    assert(host.flush_count == rows + 1);
    release();
    printf("demo scenes (%s arm): mode-36 demo, retained scene + glide + settled, eye objects, right/left/both SHOW passed\n",
           left ? "left" : "right");
}


static void test_ancs_relay(void)
{
    host_reset(0);
    uint8_t op[1] = { 3 };
    host_reply *r = command(KEY_ANCS_CONTROL, op, 1);
    assert(r->len == 12 && r->data[0] == STATUS_OK && r->data[1] == 'A' && r->data[2] == 'N' && r->data[3] == 1 &&
           r->data[4] == 4 && r->data[5] == 0 && r->data[6] == 1);
    assert(glassly_ancs_leased() == 0);
    static char message[300];
    for (unsigned i = 0; i < sizeof message - 1; i++) message[i] = (char)('a' + i % 26);
    message[sizeof message - 1] = 0;
    uintptr_t intake[10] = { 0x11223344u, 7, 0, (uintptr_t)"com.example.chat", (uintptr_t)"Title", (uintptr_t)"",
                             (uintptr_t)message, 0, 0, (uintptr_t)"20261114T153000" };
    unsigned before = host.reply_count;
    assert(glassly_ancs_intake(intake) == 0 && host.reply_count == before);
    assert(NIMO_RAM->ancs_notifications == 1 && NIMO_RAM->ancs_drops == 1);
    op[0] = 1;
    r = command(KEY_ANCS_CONTROL, op, 1);
    assert(r->data[5] == 1 && NIMO_RAM->ancs_lease_until == host.now + 90000u);
    assert(glassly_ancs_leased() == 1 && NIMO_RAM->ancs_allowed == 1);
    before = host.reply_count;
    assert(glassly_ancs_intake(intake) == 1);
    assert(host.reply_count - before == 1 + 7 + 3);
    host_reply *src = &host.replies[before];
    assert(src->cmd == GLASSLY_CMD && src->key == KEY_ANCS_RECORD && src->len == 13);
    assert(src->data[0] == 0 && src->data[1] == 'A' && src->data[2] == 'N' && src->data[3] == 1 && src->data[4] == 1);
    assert(src->data[5] == 0 && src->data[7] == 7 && src->data[9] == 0x44 && src->data[12] == 0x11);
    host_reply *app = &host.replies[before + 1];
    assert(app->data[4] == 2 && app->data[9] == 0 && app->data[10] == 16 && app->data[11] == 0 && app->data[12] == 0 &&
           app->data[13] == 0 && !memcmp(app->data + 14, "com.example.chat", 16) && app->len == 14 + 16);
    host_reply *sub = &host.replies[before + 3];
    assert(sub->data[9] == 2 && sub->data[10] == 0 && sub->data[11] == 0 && sub->len == 14);
    host_reply *msg1 = &host.replies[before + 4], *msg3 = &host.replies[before + 6];
    assert(msg1->data[9] == 3 && msg1->data[10] == 260 % 256 && msg1->data[11] == 260 / 256 && msg1->len == 14 + 128);
    assert(msg3->data[12] == 0 && msg3->data[13] == 1 && msg3->len == 14 + 4);
    host_reply *size = &host.replies[before + 7];
    assert(size->data[9] == 4 && size->data[10] == 0 && size->len == 14);
    host_reply *date = &host.replies[before + 8];
    assert(date->data[9] == 5 && date->data[10] == 15 && !memcmp(date->data + 14, "20261114T153000", 15));
    assert(host.replies[before + 10].data[9] == 7);
    assert(NIMO_RAM->ancs_sent == 11 && NIMO_RAM->ancs_notifications == 2 && NIMO_RAM->ancs_drops == 1);
    op[0] = 3;
    r = command(KEY_ANCS_CONTROL, op, 1);
    assert(r->data[5] == 1 && r->data[7] == 1 && r->data[8] == 0 && r->data[9] == 11 && r->data[10] == 0);
    host.now += 90001u;
    assert(glassly_ancs_leased() == 0);
    op[0] = 5;
    r = command(KEY_ANCS_CONTROL, op, 1);
    assert(r->data[5] == 0);
    op[0] = 1;
    command(KEY_ANCS_CONTROL, op, 1);
    op[0] = 2;
    r = command(KEY_ANCS_CONTROL, op, 1);
    assert(r->data[5] == 0 && NIMO_RAM->ancs_lease_until == 0);
    op[0] = 4;
    assert(command(KEY_ANCS_CONTROL, op, 1)->data[0] == STATUS_UNSUPPORTED);
    uint8_t two[2] = { 1, 1 };
    assert(command(KEY_ANCS_CONTROL, two, 2)->data[0] == STATUS_INVALID);
    assert(host.allocations == 0);
    printf("notification relay: lease, whitelist, 11 records, drop passed\n");
}

static void test_v11_idle_input_and_peer_relay(void)
{
    host_reset(0);
    uint8_t enable = 1;
    assert(command(KEY_INPUT_CONTROL, &enable, 1)->data[0] == STATUS_OK);
    unsigned replies = host.reply_count;
    assert(!NIMO_RAM->owned && glassly_input(0x86, 0, 0) == 1 && host.reply_count == replies);
    glassly_head_event(1);
    host_run_ui();
    assert(last()->key == KEY_INPUT && last()->data[1] == 0x86);
    host.now += NIMO_INPUT_LEASE_MS + 1;
    assert(glassly_input(0x87, 0, 0) == 0);
    acquire();
    uint8_t level = 3;
    command(KEY_BRIGHTNESS, &level, 1);
    level = 255;
    assert(command(KEY_BRIGHTNESS, &level, 1)->data[0] == STATUS_OK);
    assert(NIMO_RAM->owned && !NIMO_RAM->brightness_changed);
    assert(glassly_input(NIMO_MSG_AUTO_BRIGHTNESS, 0, 0) == 0);
    release();
    command(KEY_ANCS_CONTROL, &enable, 1);
    uintptr_t intake[10] = { 123, 7, 0, (uintptr_t)"com.example.chat", (uintptr_t)"Title", 0,
                             (uintptr_t)"Message", 0, 0, 0 };
    host.master = 0;
    unsigned before = host.reply_count;
    assert(glassly_ancs_intake(intake) == 1 && host.peer_count == 9 && host.reply_count == before);
    host.master = 1;
    for (unsigned i = 0; i < host.peer_count; i++) {
        assert(host.peer[i].key == NIMO_MSG_ANCS_RELAY);
        assert(glassly_input(host.peer[i].key, host.peer[i].data, host.peer[i].len) == 1);
        assert(last()->key == KEY_ANCS_RECORD && last()->len == host.peer[i].len);
    }
    host.master = 0;
    host.peer_error = -7;
    assert(glassly_ancs_intake(intake) == 0 && NIMO_RAM->ancs_send_errors == 9);
    printf("v11: idle input lease, auto brightness unlock, peer ANCS and fail-open passed\n");
}

static host_reply *imu_control(uint8_t op)
{
    host_reply *r = command(KEY_IMU_CONTROL, &op, 1);
    assert(r->key == KEY_IMU_CONTROL && r->len == 7 && r->data[0] == STATUS_OK && r->data[1] == op);
    return r;
}

static void test_v12_head_and_imu(void)
{
    host_reset(0);
    unsigned before = host.reply_count;
    glassly_head_event(1);
    assert(host.queue_count == 0 && host.reply_count == before && NIMO_RAM->heads == 0);
    uint8_t enable = 1;
    command(KEY_INPUT_CONTROL, &enable, 1);
    glassly_head_event(1);
    glassly_head_event(0);
    assert(host_run_ui() == 2);
    host_reply *up = &host.replies[host.reply_count - 2];
    assert(up->key == KEY_INPUT && up->len == 3 && up->data[0] == STATUS_OK && up->data[1] == 0x86 && up->data[2] == 0);
    assert(last()->data[1] == 0x87 && NIMO_RAM->heads == 2);
    assert(glassly_input(0x87, 0, 0) == 1);
    host.queue_fail = 1;
    glassly_head_event(1);
    assert(NIMO_RAM->busy == 1);
    host.queue_fail = 0;

    int16_t records[40 * 7];
    for (unsigned i = 0; i < 40; i++)
        for (unsigned j = 0; j < 7; j++) records[i * 7 + j] = (int16_t)(j < 3 ? (int)(i * 10 + j) - 200 : 0x7777);
    before = host.reply_count;
    glassly_imu_batch(records, 40);
    assert(host.queue_count == 0 && host.still_resets == 0 && NIMO_RAM->imu_write == 0);
    imu_control(1);
    glassly_imu_batch(records, 40);
    glassly_imu_batch(records, 10);
    assert(host.queue_count == 1 && host.still_resets == 2 && NIMO_RAM->imu_write == 50);
    host.now += 7;
    host_run_ui();
    host_reply *r = last();
    assert(r->key == KEY_IMU && r->len == 9 + 50 * 6 && r->data[0] == STATUS_OK);
    assert(r->data[1] == 1 && r->data[2] == 0 && r->data[3] == 0 && r->data[4] == 50);
    assert(r->data[5] == (uint8_t)(host.now - 7) && r->data[6] == (uint8_t)((host.now - 7) >> 8));
    assert((int16_t)(r->data[9] | r->data[10] << 8) == -200 && (int16_t)(r->data[13] | r->data[14] << 8) == -198);
    const uint8_t *s41 = r->data + 9 + 41 * 6;
    assert((int16_t)(s41[0] | s41[1] << 8) == -190);

    glassly_imu_batch(records, 40);
    glassly_imu_batch(records, 40);
    assert(NIMO_RAM->imu_overruns == 16 && host.queue_count == 1);
    host_run_ui();
    assert(last()->key == KEY_IMU && last()->data[4] == 64 && last()->data[3] == 16);
    assert(NIMO_RAM->imu_read == NIMO_RAM->imu_write);

    host_reply *status = imu_control(1);
    assert(status->data[2] == 16 && status->data[3] == 2 && status->data[5] == 3);
    host.now += NIMO_IMU_LEASE_MS + 1;
    glassly_imu_batch(records, 5);
    assert(host.queue_count == 0 && host.still_resets == 4);
    imu_control(1);
    imu_control(0);
    glassly_imu_batch(records, 5);
    assert(host.queue_count == 0);
    uint8_t bad = 2;
    assert(command(KEY_IMU_CONTROL, &bad, 1)->data[0] == STATUS_INVALID);
    printf("v12: detector head events, IMU lease, ring, overruns and stillness reset passed\n");
}

static void put_pixel(uint8_t *fb, int x, int y, unsigned v)
{
    uint8_t *p = fb + y * NIMO_PANEL_STRIDE + x / 2;
    *p = x & 1 ? (uint8_t)((*p & 0xF0u) | v) : (uint8_t)((*p & 0x0Fu) | (v << 4));
}

static void ref_text(uint8_t *fb, int x, int y, unsigned options, const char *s, int right, int bottom)
{
    const nimo_font *f = &nimo_host_text_font;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned cp = *p;
        if (cp < 32) {
            x += (int)cp - 11;
            continue;
        }
        if (cp >= 0xC2 && cp <= 0xDF) cp = ((cp & 31u) << 6) | (*++p & 63u);
        nimo_glyph_dsc d;
        assert(nimo_font_glyph(f, &d, cp, 0));
        const uint8_t *bits = f->dsc->glyph_bitmap + (f->dsc->glyph_dsc[d.gid].index_adv & 0xFFFFFu);
        int gx = x + d.ofs_x, gy = y + f->line_height - f->base_line - d.ofs_y - d.box_h;
        for (int j = 0; j < d.box_h; j++)
            for (int i = 0; i < d.box_w; i++) {
                int px = gx + i, py = gy + j;
                if (px < 0 || py < 0 || px >= right || py >= bottom) continue;
                unsigned k = (unsigned)(j * d.box_w + i), v = (bits[k / 2] >> (k & 1 ? 0 : 4)) & 15u;
                if (v == 0 && (options & 16u)) continue;
                if (options & 32u) v = 15u - v;
                put_pixel(fb, px, py, v * (options & 15u) / 15u);
            }
        x += d.adv_w;
    }
}

static uint32_t text_line(uint8_t *m, int x, int y, unsigned options, const char *s, size_t n)
{
    m[0] = 15;
    w16(m + 1, (unsigned)x);
    w16(m + 3, (unsigned)y);
    m[5] = (uint8_t)options;
    m[6] = (uint8_t)n;
    memcpy(m + 7, s, n);
    return (uint32_t)(7 + n);
}

static host_reply *text(int x, int y, unsigned options, const char *s)
{
    uint8_t m[300];
    return scene(m, text_line(m, x, y, options, s, strlen(s)));
}

static uint8_t text_ref[NIMO_FRAME_BYTES];

static void expect_canvas_is_ref(void)
{
    if (memcmp(session()->shadow, text_ref, NIMO_FRAME_BYTES) == 0) return;
    for (unsigned i = 0; i < NIMO_FRAME_BYTES; i++)
        if (session()->shadow[i] != text_ref[i]) {
            fprintf(stderr, "canvas differs from the reference at byte %u (x %u, y %u)\n", i, i % 270 * 2, i / 270);
            break;
        }
    assert(0);
}

static void test_builtin_text(void)
{
    host_reset(1);
    request_id = 0;
    acquire();
    reset_scene();
    memset(text_ref, 0, sizeof text_ref);
    unsigned flushes = host.flush_count;
    host_reply *r = text(10, 20, 0x1F, "Ag y");
    assert(r->len == 1 && r->data[0] == STATUS_OK);
    ref_text(text_ref, 10, 20, 0x1F, "Ag y", NIMO_PANEL_W, NIMO_PANEL_H);
    expect_canvas_is_ref();
    assert(host.flush_count == flushes + 1 && host.flushes[flushes].row0 >= 20 &&
           host.flushes[flushes].row0 + host.flushes[flushes].nrows <= 20 + 18 && panel_matches_shadow());
    assert(pixel(session()->shadow, 11, 22) == 1 && pixel(session()->shadow, 12, 22) == 8);
    assert(pixel(session()->shadow, 10, 22) == 0 && pixel(session()->shadow, 11, 21) == 0);

    text(100, 40, 0x1F, "A\x0d" "B\x05" "C");
    ref_text(text_ref, 100, 40, 0x1F, "A\x0d" "B\x05" "C", NIMO_PANEL_W, NIMO_PANEL_H);
    expect_canvas_is_ref();
    text(100, 40, 0x07, "xyz");
    ref_text(text_ref, 100, 40, 0x07, "xyz", NIMO_PANEL_W, NIMO_PANEL_H);
    text(200, 40, 0x2F, "Inv");
    ref_text(text_ref, 200, 40, 0x2F, "Inv", NIMO_PANEL_W, NIMO_PANEL_H);
    text(300, 40, 0x1F, "21\xc2\xb0" "C");
    ref_text(text_ref, 300, 40, 0x1F, "21\xc2\xb0" "C", NIMO_PANEL_W, NIMO_PANEL_H);
    text(-5, -10, 0x1F, "Wq");
    ref_text(text_ref, -5, -10, 0x1F, "Wq", NIMO_PANEL_W, NIMO_PANEL_H);
    text(530, 268, 0x1F, "Mjk");
    ref_text(text_ref, 530, 268, 0x1F, "Mjk", NIMO_PANEL_W, NIMO_PANEL_H);
    expect_canvas_is_ref();
    assert(panel_matches_shadow() && NIMO_RAM->scene_failures == 0);

    static const char *const refused[] = { "caf\xc3\xa9", "ab\xc3", "\xe0\x80\x80", "\xc0\xaf", "\xed\xa0\x80" };
    flushes = host.flush_count;
    for (unsigned i = 0; i < sizeof refused / sizeof refused[0]; i++)
        assert(text(50, 150, 0x1F, refused[i])->data[0] == STATUS_INVALID);
    uint8_t m[300];
    uint32_t n = text_line(m, 50, 150, 0x1F, "a\0b", 3);
    assert(scene(m, n)->data[0] == STATUS_INVALID);
    n = text_line(m, 50, 150, 0x1F, "abc", 3);
    assert(scene(m, n - 1)->data[0] == STATUS_INVALID && scene(m, 6)->data[0] == STATUS_INVALID);
    m[6] = 2;
    assert(scene(m, n)->data[0] == STATUS_INVALID);
    expect_canvas_is_ref();
    assert(host.flush_count == flushes && NIMO_RAM->scene_failures == 9);
    char longest[256];
    memset(longest, 'm', 255);
    longest[255] = 0;
    assert(text(0, 240, 0x1F, longest)->data[0] == STATUS_OK);
    ref_text(text_ref, 0, 240, 0x1F, longest, NIMO_PANEL_W, NIMO_PANEL_H);
    expect_canvas_is_ref();

    uint8_t b[64] = { 8, 1 };
    n = text_line(b + 4, 400, 100, 0x1F, "Hi", 2);
    w16(b + 2, n);
    flushes = host.flush_count;
    assert(scene(b, n + 4)->data[0] == STATUS_OK);
    ref_text(text_ref, 400, 100, 0x1F, "Hi", NIMO_PANEL_W, NIMO_PANEL_H);
    expect_canvas_is_ref();
    assert(host.flush_count == flushes + 1 && host.flushes[flushes].row0 >= 100 &&
           host.flushes[flushes].row0 + host.flushes[flushes].nrows <= 118 && panel_matches_shadow());

    reset_scene();
    uint8_t put[80] = { 37 };
    uint32_t at = 5;
    static const struct { uint32_t id; int x, y, w, h; unsigned options; const char *s; } objects[] = {
        { 0x31, 20, 60, 0, 0, 0x1F, "Retained" },
        { 0x32, 20, 90, 30, 12, 0x1A, "Clipped text" },
    };
    for (unsigned i = 0; i < 2; i++) {
        size_t len = strlen(objects[i].s);
        put[at] = 1;
        w32(put + at + 1, objects[i].id);
        w32(put + at + 5, 1);
        uint8_t *rec = put + at + 9;
        rec[0] = 17; rec[1] = 1; rec[2] = (uint8_t)objects[i].options; rec[3] = 0;
        w16(rec + 4, (unsigned)objects[i].x); w16(rec + 6, (unsigned)objects[i].y);
        w16(rec + 8, (unsigned)objects[i].w); w16(rec + 10, (unsigned)objects[i].h);
        rec[12] = (uint8_t)len;
        memcpy(rec + 13, objects[i].s, len);
        at += 9 + 13 + (uint32_t)len;
    }
    assert(cache_status(scene(put, at)) == 0);
    uint32_t ids[2] = { 0x31, 0x32 };
    show(ids, 2, 0);
    memset(text_ref, 0, sizeof text_ref);
    ref_text(text_ref, 20, 60, 0x1F, "Retained", NIMO_PANEL_W, NIMO_PANEL_H);
    ref_text(text_ref, 20, 90, 0x1A, "Clipped text", 20 + 30, 90 + 12);
    expect_canvas_is_ref();
    assert(panel_matches_shadow() && host.glyph_lookups > 0);
    release();
    printf("built-in text: mode 15, pen bytes, levels, inversion, UTF-8, clipping, refusals, bundles, TEXT_INLINE passed\n");
}

static host_reply *light_control(const uint8_t *payload, uint32_t len, unsigned leased, unsigned interval)
{
    host_reply *r = command(KEY_LIGHT_CONTROL, payload, len);
    assert(r->key == KEY_LIGHT_CONTROL && r->len == 9 && r->data[0] == STATUS_OK && r->data[1] == leased);
    assert((unsigned)(r->data[3] | r->data[4] << 8) == interval);
    return r;
}

static void light_request(const uint8_t *payload, uint32_t len)
{
    assert(glassly_command(GLASSLY_CMD, KEY_LIGHT_CONTROL, payload, len) == 1);
}

static void test_v13_light(void)
{
    static const uint8_t start500[] = { 1, 0xF4, 0x01 }, start50[] = { 1, 50, 0 }, start9000[] = { 1, 0x28, 0x23 };
    static const uint8_t stop[] = { 0 }, bad_op[] = { 2 }, short_start[] = { 1, 0xF4 };

    host_reset(1);
    host.master = 0;
    light_request(start500, sizeof start500);
    light_request(start500, sizeof start500);
    assert(NIMO_RAM->light_interval == 500 && host.queue_count == 1);
    assert(host_run_ui() == 1 && host.light_timer_live && host.light_timer_period == 500);
    host.light_lux = 321;
    nimo_host_panel_brightness = 12;
    host_light_tick();
    assert(nimo_host_light_powered && host.light_power_on == 1 && host.light_reads == 0 && host.peer_count == 0);
    host.now += 500;
    host_light_tick();
    assert(host.peer_count == 1 && host.reply_count == 0);
    host_reply *p = &host.peer[0];
    assert(p->key == NIMO_MSG_LIGHT_RELAY && p->len == 11 && p->data[0] == STATUS_OK);
    assert(p->data[1] == 1 && p->data[2] == 0 && p->data[3] == 1);
    assert((p->data[4] | p->data[5] << 8) == 321 && p->data[10] == 12);
    assert((uint32_t)(p->data[6] | p->data[7] << 8 | p->data[8] << 16 | (uint32_t)p->data[9] << 24) == host.now);
    uint8_t handed[11];
    memcpy(handed, p->data, sizeof handed);

    host.light_read_rc = 1;
    host_light_tick();
    assert(host.peer_count == 1 && NIMO_RAM->light_failures == 1);
    host.light_read_rc = 0;
    host.peer_error = -7;
    host_light_tick();
    assert(host.peer_count == 1 && NIMO_RAM->light_failures == 2 && NIMO_RAM->light_samples == 1);
    host.peer_error = 0;

    light_request(start50, sizeof start50);
    host_run_ui();
    assert(host.light_timer_live && host.light_timer_period == 200 && host.light_timers_created == 2 &&
           host.light_timers_deleted == 1);
    light_request(start9000, sizeof start9000);
    host_run_ui();
    assert(host.light_timer_period == 5000);
    nimo_host_light_powered = 0;
    host_light_tick();
    assert(nimo_host_light_powered && host.light_power_on == 2);
    nimo_host_light_wanted = 1;
    host.light_lux = 65000;
    host_light_tick();
    assert(host.peer_count == 2 && host.peer[1].data[1] == 2 && host.peer[1].data[3] == 3 &&
           (host.peer[1].data[4] | host.peer[1].data[5] << 8) == 65000);

    host.now += NIMO_LIGHT_LEASE_MS + 1;
    host_light_tick();
    assert(host.peer_count == 2 && host.queue_count == 1);
    host_run_ui();
    assert(!host.light_timer_live && nimo_host_light_powered && host.light_power_off == 0 && !NIMO_RAM->light_forced);

    nimo_host_light_wanted = 0;
    nimo_host_light_powered = 0;
    light_request(start500, sizeof start500);
    host_run_ui();
    host_light_tick();
    assert(nimo_host_light_powered && NIMO_RAM->light_forced);
    light_request(stop, sizeof stop);
    host_run_ui();
    assert(!host.light_timer_live && !nimo_host_light_powered && host.light_power_off == 1);
    nimo_host_light_factory = 1;
    light_request(start500, sizeof start500);
    host_run_ui();
    host_light_tick();
    light_request(stop, sizeof stop);
    host_run_ui();
    assert(nimo_host_light_powered && host.light_power_off == 1);

    host.light_power_rc = 1;
    nimo_host_light_powered = 0;
    nimo_host_light_factory = 0;
    unsigned failures = NIMO_RAM->light_failures;
    light_request(start500, sizeof start500);
    host_run_ui();
    host_light_tick();
    assert(!nimo_host_light_powered && NIMO_RAM->light_failures == failures + 1 && !NIMO_RAM->light_forced);
    host.queue_fail = 1;
    light_request(stop, sizeof stop);
    assert(NIMO_RAM->busy == 1 && host.light_timer_live && !NIMO_RAM->light_posted);
    host.queue_fail = 0;
    host_light_tick();
    assert(host_run_ui() == 1 && !host.light_timer_live);

    host_reset(0);
    host_reply *r = light_control(start500, sizeof start500, 1, 500);
    assert(r->data[2] == 0 && host.queue_count == 0 && !host.light_timer_live);
    unsigned replies = host.reply_count;
    assert(glassly_input(NIMO_MSG_LIGHT_RELAY, handed, sizeof handed) == 1);
    assert(host.reply_count == replies + 1 && last()->key == KEY_LIGHT && last()->len == 11);
    assert(!memcmp(last()->data, handed, sizeof handed));
    assert(glassly_input(NIMO_MSG_LIGHT_RELAY, handed, sizeof handed - 1) == 1 && host.reply_count == replies + 1);
    assert(glassly_input(NIMO_MSG_LIGHT_RELAY, 0, 0) == 1 && host.reply_count == replies + 1);
    r = light_control(start500, sizeof start500, 1, 500);
    assert((r->data[5] | r->data[6] << 8) == 1 && (r->data[7] | r->data[8] << 8) == 0);
    light_control(stop, sizeof stop, 0, 500);
    assert(glassly_input(NIMO_MSG_LIGHT_RELAY, handed, sizeof handed) == 1 && host.reply_count == replies + 3);
    assert(command(KEY_LIGHT_CONTROL, bad_op, sizeof bad_op)->data[0] == STATUS_INVALID);
    assert(command(KEY_LIGHT_CONTROL, short_start, sizeof short_start)->data[0] == STATUS_INVALID);
    assert(command(KEY_LIGHT_CONTROL, 0, 0)->data[0] == STATUS_INVALID);

    host_reset(1);
    r = light_control(start500, sizeof start500, 1, 500);
    assert(r->data[2] == 1);
    host_run_ui();
    nimo_host_light_powered = 1;
    nimo_host_light_wanted = 1;
    host.light_lux = 7;
    host_light_tick();
    assert(host.peer_count == 0 && last()->key == KEY_LIGHT && last()->data[3] == 2 && last()->data[4] == 7);
    assert(host.light_power_on == 0);
    printf("v13: light lease, sampling timer, forced power and its restore, peer hand-over and master send passed\n");
}

static void test_v14_dark_and_lease(void)
{
    host_reset(0);
    request_id = 0;
    acquire();
    assert(NIMO_RAM->dark == 1 && NIMO_RAM->darks == 1 && host.wakes == 0);
    assert(host.timer_period == 100);
    host.now += NIMO_PUMP_MS;
    nimo_host_lit = 1;
    nimo_host_blank_ticks = 0;
    host_timer_tick();
    assert(nimo_host_lit == 0 && nimo_host_blank_ticks == 0);

    reset_scene();
    put_rect(1, 5, 5, 10, 5, 7);
    uint32_t one[1] = { 1 };
    show(one, 1, 0);
    assert(NIMO_RAM->dark == 0 && nimo_host_lit == 1 && host.wakes == 0 && panel_matches_shadow());
    host.now += NIMO_PUMP_MS;
    nimo_host_lit = 0;
    host_timer_tick();
    assert(nimo_host_lit == 1);

    uint8_t hide[7] = { 39, 0, 0, 0, 0, 1, 0 };
    assert(cache_status(scene(hide, sizeof hide)) == 0);
    assert(NIMO_RAM->dark == 1 && NIMO_RAM->darks == 2 && nimo_host_lit == 0);
    assert(host.timer_period == 100);
    nimo_host_blank_ticks = 2;
    host.now += NIMO_PUMP_MS;
    host_timer_tick();
    assert(nimo_host_lit == 0 && nimo_host_blank_ticks == 2);

    nimo_host_display_on = 0;
    unsigned flushes = host.flush_count;
    show(one, 1, 0);
    assert(host.wakes == 1 && nimo_host_display_on == 1 && NIMO_RAM->dark == 0 && NIMO_RAM->wakes == 1);
    assert(host.timer_period == 10);
    assert(host.flush_count > flushes && pixel(host.panel, 6, 6) == 7 && panel_matches_shadow());

    nimo_host_display_on = 0;
    host.flush_rc = -1;
    assert(cache_status(scene(hide, sizeof hide)) == 0);
    assert(host.timer_period == 10);
    host.flush_rc = 0;
    nimo_host_display_on = 1;
    flushes = host.flush_count;
    host.now += NIMO_PUMP_MS;
    host_timer_tick();
    assert(host.flush_count == flushes + 1 && panel_matches_shadow() && NIMO_RAM->dark == 1);
    flushes = host.flush_count;
    host.now += NIMO_PUMP_MS;
    host_timer_tick();
    assert(host.flush_count == flushes);

    host.now += NIMO_DISPLAY_LEASE_MS - 1000u;
    host_reply *r = command(KEY_ACQUIRE, (const uint8_t *)"\x01", 1);
    assert(r->key == KEY_ACQUIRE && r->len == 4 && r->data[0] == STATUS_OK && r->data[1] == 0xFF);
    assert(host.flush_count == flushes && NIMO_RAM->display_lease_until == host.now + NIMO_DISPLAY_LEASE_MS);
    host.now += 2000u;
    host_timer_tick();
    assert(NIMO_RAM->owned && session());

    host.now += NIMO_DISPLAY_LEASE_MS;
    host_timer_tick();
    assert(NIMO_RAM->expiry_posted == 1);
    host_timer_tick();
    host_run_ui();
    assert(!NIMO_RAM->owned && !session() && !host.timer_live && NIMO_RAM->display_lease_until == 0);
    assert(NIMO_RAM->dark == 0 && !NIMO_RAM->expiry_posted && last()->key == KEY_RELEASE);
    assert(!NIMO_RAM->pinned && host.allocations == 0 && host.heap_used == 0);
    r = command(KEY_ACQUIRE, (const uint8_t *)"\x01", 1);
    assert(r->len == 4 && r->data[0] == STATUS_NOT_OWNED && !NIMO_RAM->owned && !session() && !host.timer_live);
    printf("v14: dark canvas lets the stock auto-off run, the gate keeps it dark, content wakes the display, the lease is renewed and expires\n");
}

static int panel_black(void)
{
    for (unsigned i = 0; i < NIMO_FRAME_BYTES; i++)
        if (host.panel[i] != 0) return 0;
    return 1;
}

static host_reply *eye_panel(uint8_t off)
{
    host_reply *r = command(KEY_EYE_PANEL, &off, 1);
    assert(r->key == KEY_EYE_PANEL && r->len == 4 && r->data[0] == STATUS_OK && r->data[1] == off);
    assert(r->data[2] == (NIMO_IS_LEFT ? 1 : 2) && NIMO_RAM->eye_off == off);
    return r;
}

static void test_v15_eye_panel(int left)
{
    host_reset(left);
    request_id = 0;
    acquire();
    reset_scene();
    put_rect(1, 10, 5, 20, 5, 9);
    uint32_t one[1] = { 1 }, both[2] = { 1, 2 };
    show(one, 1, 0);
    assert(panel_matches_shadow() && NIMO_RAM->dark == 0);
    uint8_t mine = left ? 1 : 2, other = left ? 2 : 1;

    unsigned flushes = host.flush_count;
    eye_panel(other);
    assert(host.flush_count == flushes && panel_matches_shadow());
    put_rect(2, 10, 50, 20, 10, 12);
    show(both, 2, 0);
    assert(host.flush_count > flushes && panel_matches_shadow() && pixel(host.panel, 12, 52) == 12);

    flushes = host.flush_count;
    unsigned errors = NIMO_RAM->flush_errors, allocations = host.allocations;
    eye_panel(mine);
    assert(host.flush_count == flushes + NIMO_PANEL_H / 20u);
    for (unsigned i = 0; i < NIMO_PANEL_H / 20u; i++) expect_flush(flushes + i, i * 20u, 20u);
    assert(panel_black() && NIMO_RAM->dark == 1 && host.allocations == allocations && host.lock_depth == 0);
    nimo_host_lit = 1;
    host.now += NIMO_PUMP_MS;
    host_timer_tick();
    assert(nimo_host_lit == 0);

    flushes = host.flush_count;
    put_rect(3, 200, 100, 4, 4, 3);
    uint32_t three[3] = { 1, 2, 3 };
    show(three, 3, 0);
    uint8_t lens = left ? 0x10 : 0x20;
    show(both, 2, lens);
    host.now += NIMO_PUMP_MS;
    host_timer_tick();
    assert(host.flush_count == flushes && panel_black() && NIMO_RAM->flush_errors == errors && nimo_host_lit == 0);

    nimo_host_display_on = 0;
    eye_panel(0);
    assert(host.wakes == 1 && nimo_host_display_on == 1 && NIMO_RAM->dark == 0 && nimo_host_lit == 1);
    expect_flush(flushes, 0, NIMO_PANEL_H);
    assert(panel_matches_shadow() && pixel(host.panel, 12, 52) == 12 && pixel(host.panel, 201, 101) == 0);

    host_reply *r = command(KEY_EYE_PANEL, (const uint8_t *)"\x03", 1);
    assert(r->len == 1 && r->data[0] == STATUS_INVALID && NIMO_RAM->eye_off == 0);
    r = command(KEY_EYE_PANEL, 0, 0);
    assert(r->len == 1 && r->data[0] == STATUS_INVALID);

    eye_panel(mine);
    assert(panel_black());
    release();
    assert(NIMO_RAM->eye_off == mine && NIMO_RAM->dark == 0);
    memset(host.panel, 0x55, sizeof host.panel);
    flushes = host.flush_count;
    r = command(KEY_ACQUIRE, 0, 0);
    assert(r->len == 4 && r->data[0] == STATUS_OK && r->data[1] == 1 && NIMO_RAM->owned && session());
    assert(host.flush_count == flushes + NIMO_PANEL_H / 20u && panel_black() && NIMO_RAM->dark == 1);
    assert(NIMO_RAM->flush_errors == errors);
    release();

    eye_panel(other);
    acquire();
    reset_scene();
    put_rect(1, 10, 5, 20, 5, 9);
    show(one, 1, 0);
    assert(panel_matches_shadow() && pixel(host.panel, 12, 6) == 9);
    eye_panel(0);
    release();
    printf("v15 (%s arm): eye panel off blanks and holds this panel, content waits, back on wakes and redraws, other-eye SHOW not flushed by the pump\n",
           left ? "left" : "right");
}

#if GLASSLY_CFW_REVISION >= 18
static void test_panel_recovery(int left)
{
    host_reset(left);
    request_id = 0;
    acquire();
    reset_scene();
    put_rect(1, 10, 5, 20, 5, 9);
    uint32_t one[] = { 1 }, both[] = { 1, 2 };
    show(one, 1, 0);
    if (left) {
        uint8_t level = 8;
        assert(command(KEY_BRIGHTNESS, &level, 1)->data[0] == STATUS_OK);
    }

    unsigned before = host.flush_count;
    memset(host.panel, 0, sizeof host.panel);
    nimo_host_panel_up = 0;
    put_rect(2, 10, 50, 20, 10, 12);
    show(both, 2, 0);
    host_timer_tick();
    assert(host.flush_count == before && host.wakes == 0);
    nimo_host_panel_up = 1;
    host_timer_tick();
    expect_flush(before, 0, NIMO_PANEL_H);
    assert(panel_matches_shadow());
    host_timer_tick();
    assert(host.flush_count == before + 1);

    before = host.flush_count;
    host.drop_panel_in_flush = 1;
    show(one, 1, 0);
    host.drop_panel_in_flush = 0;
    assert(!nimo_host_panel_up && host.flush_count == before);
    nimo_host_panel_up = 1;
    host_timer_tick();
    expect_flush(before, 0, NIMO_PANEL_H);
    assert(panel_matches_shadow());

    before = host.flush_count;
    memset(host.panel, 0, sizeof host.panel);
    nimo_host_panel_up = nimo_host_display_on = 0;
    host.refuse_wake = 1;
    for (unsigned i = 0; i < 200; ++i) {
        host.now += NIMO_PUMP_MS;
        host_timer_tick();
        if (i < 24) assert(host.wakes == 1);
    }
    assert(host.wakes == 3 && host.flush_count == before);
    host.refuse_wake = 0;
    nimo_host_display_on = nimo_host_panel_up = 1;
    host_timer_tick();
    expect_flush(before, 0, NIMO_PANEL_H);
    assert(panel_matches_shadow());

    show(both, 2, left ? 0x20 : 0x10);
    nimo_host_display_on = 0;
    host_timer_tick();
    assert(host.wakes == 3 && host.flush_count == before + 1);
    show(both, 2, 0);
    assert(host.wakes == 4 && panel_matches_shadow());
    eye_panel(left ? 1 : 2);
    nimo_host_display_on = 0;
    host_timer_tick();
    assert(host.wakes == 4 && panel_black());
    release();
    printf("v18 panel recovery passed on %s arm\n", left ? "left" : "right");
}
#endif

static uint32_t start_glide(uint32_t flush_ms)
{
    host_reset(0);
    request_id = 0;
    acquire();
    reset_scene();
    put_rect(1, 5, 5, 10, 5, 7);
    uint32_t one[1] = { 1 };
    show(one, 1, 0);
    host.flush_ms = flush_ms;
    uint8_t g[24] = { 38 };
    g[5] = 7;
    g[10] = 4; w32(g + 11, 1); w16(g + 15, 300); w16(g + 17, 0); g[19] = 60;
    g[20] = 0; g[21] = 0; g[22] = 255; g[23] = 255;
    uint32_t started = host.now;
    assert(cache_status(scene(g, sizeof g)) == 0 && session()->scene.timer_armed);
    assert(host.now == started + flush_ms && host.timer_period == NIMO_PUMP_MS);
    return started;
}

static unsigned pump_frames(uint32_t started, uint32_t first_pump, uint32_t until, uint32_t *frames, unsigned cap)
{
    unsigned n = 0;
    uint32_t pump_due = started + first_pump;
    for (;;) {
        if ((int32_t)(host.now - pump_due) < 0) host.now = pump_due;
        if (host.now - started >= until) return n;
        pump_due = host.now + NIMO_PUMP_MS;
        unsigned before = host.flush_count;
        host_timer_tick();
        if (host.flush_count == before) continue;
        assert(host.flush_count == before + 1 && n < cap);
        expect_rows(before, 5, 10);
        frames[n++] = host.flushes[before].at - started;
    }
}

static void expect_first_second(uint32_t flush_ms, const uint32_t *expected, unsigned count)
{
    uint32_t frames[64];
    uint32_t started = start_glide(flush_ms);
    unsigned n = pump_frames(started, NIMO_PUMP_MS, 1000, frames, 64);
    printf("frame schedule: %u ms flush, 10 ms pump, 33 ms period: %u frames in the first second at", flush_ms, n);
    for (unsigned i = 0; i < n; i++) printf(" %u", frames[i]);
    printf("\n");
    assert(n == count);
    for (unsigned i = 0; i < n; i++) assert(frames[i] == expected[i]);
    assert(panel_matches_shadow());
}

static void test_frame_schedule(void)
{
#if GLASSLY_CFW_REVISION >= 20
    static const uint32_t every_slot[30] = {
        40, 70, 100, 140, 170, 200, 240, 270, 300, 330, 370, 400, 430, 470, 500,
        530, 570, 600, 630, 660, 700, 730, 760, 800, 830, 860, 900, 930, 960, 990,
    };
    static const uint32_t every_slot_three_quarters_busy[30] = {
        34, 68, 102, 136, 170, 204, 238, 272, 306, 330, 364, 398, 432, 466, 500,
        534, 568, 602, 636, 660, 694, 728, 762, 796, 830, 864, 898, 932, 966, 990,
    };
    static const uint32_t next_slot_after_each_write[18] = {
        40, 100, 140, 200, 240, 300, 370, 430, 470, 530, 570, 630, 700, 760, 800, 860, 900, 960,
    };
    static const uint32_t every_other_slot[15] = {
        40, 100, 170, 240, 300, 370, 430, 500, 570, 630, 700, 760, 830, 900, 960,
    };
    expect_first_second(0, every_slot, 30);
    expect_first_second(8, every_slot, 30);
    expect_first_second(24, every_slot_three_quarters_busy, 30);
    expect_first_second(30, next_slot_after_each_write, 18);
    expect_first_second(40, every_other_slot, 15);

    uint32_t frames[64];
    uint32_t started = start_glide(8);
    assert(pump_frames(started, NIMO_PUMP_MS, 2100, frames, 64) == 60 && frames[59] == 1980);
    assert(!session()->scene.timer_armed && last()->key == KEY_SETTLED);
    assert(pixel(host.panel, 306, 6) == 7 && pixel(host.panel, 6, 6) == 0 && panel_matches_shadow());

    started = start_glide(8);
    assert(pump_frames(started, NIMO_PUMP_MS, 110, frames, 64) == 3 && frames[2] == 100);
    assert(pump_frames(started, 300, 400, frames, 64) == 3);
    assert(frames[0] == 300 && frames[1] == 330 && frames[2] == 370);
    printf("v20: frames keep the 33 ms phase of their animation, a frame over three quarters of a period waits for the next slot, a stalled pump resumes on the next slot\n");
#else
    uint32_t every_50[20], every_64[16], every_70[14], every_80[12], every_40[24];
    for (unsigned i = 0; i < 24; i++) every_40[i] = 40 + 40 * i;
    for (unsigned i = 0; i < 20; i++) every_50[i] = 40 + 50 * i;
    for (unsigned i = 0; i < 16; i++) every_64[i] = 34 + 64 * i;
    for (unsigned i = 0; i < 14; i++) every_70[i] = 40 + 70 * i;
    for (unsigned i = 0; i < 12; i++) every_80[i] = 40 + 80 * i;
    expect_first_second(0, every_40, 24);
    expect_first_second(8, every_50, 20);
    expect_first_second(24, every_64, 16);
    expect_first_second(30, every_70, 14);
    expect_first_second(40, every_80, 12);
    printf("before v20: every frame waits a full period after the one before it has been written\n");
#endif
}

#if GLASSLY_CFW_REVISION >= 20
static int shadow_black(void)
{
    for (unsigned i = 0; i < NIMO_FRAME_BYTES; i++)
        if (session()->shadow[i] != 0) return 0;
    return 1;
}

static void test_v20_lit_word(void)
{
    host_reset(1);
    request_id = 0;
    acquire();
    assert(NIMO_RAM->dark == 1 && shadow_black() && session()->lit_word == 0);
    reset_scene();
    put_rect(1, 20, 270, 30, 6, 9);
    put_rect(2, 20, 4, 30, 6, 9);
    uint32_t low[1] = { 1 }, high[1] = { 2 }, both[2] = { 1, 2 };
    uint32_t low_row = 270u * NIMO_PANEL_STRIDE / 4u, high_row_end = 10u * NIMO_PANEL_STRIDE / 4u;

    show(low, 1, 0);
    uint16_t remembered = session()->lit_word;
    assert(NIMO_RAM->dark == 0 && !shadow_black() && remembered >= low_row && panel_matches_shadow());
    show(both, 2, 0);
    assert(NIMO_RAM->dark == 0 && session()->lit_word == remembered && pixel(host.panel, 22, 6) == 9);
    show(high, 1, 0);
    assert(NIMO_RAM->dark == 0 && !shadow_black() && session()->lit_word < high_row_end);
    assert(pixel(host.panel, 22, 272) == 0 && panel_matches_shadow());

    unsigned darks = NIMO_RAM->darks;
    uint8_t hide[7] = { 39, 0, 0, 0, 0, 1, 0 };
    assert(cache_status(scene(hide, sizeof hide)) == 0);
    assert(NIMO_RAM->dark == 1 && NIMO_RAM->darks == darks + 1 && shadow_black() && nimo_host_lit == 0);
    show(low, 1, 0);
    assert(NIMO_RAM->dark == 0 && session()->lit_word >= low_row && nimo_host_lit == 1 && panel_matches_shadow());

    uint8_t pattern = 2;
    host_reply *r = command(KEY_DRAW_TEST, &pattern, 1);
    assert(r->data[0] == STATUS_OK && NIMO_RAM->dark == 1 && shadow_black());
    release();
    printf("v20: the black check starts at the last lit word, wraps around, and still finds a canvas that went black\n");
}
#endif

#if GLASSLY_CFW_REVISION >= 21
static const uint8_t off_payload[] = { 'O', 'F', 'F' };

static void expect_power_off_started(unsigned events)
{
    assert(host.power_timer_live && host.app_event_count == events && host.app_post_count == 1);
    assert(host.app_posts[0].group == NIMO_APP_GROUP && host.app_posts[0].id == NIMO_APP_ARMS_CLOSED);
    for (unsigned i = 0; i < events; i++) assert(host.app_events[i] == NIMO_EVENT_POWER_OFF);
}

static void test_v21_power_off(int master)
{
    host_reset(!master);
    host.master = 1;
    static const uint8_t wrong[] = { 'O', 'F', 'N' };
    assert(command(KEY_POWER_OFF, 0, 0)->data[0] == STATUS_INVALID);
    assert(command(KEY_POWER_OFF, off_payload, 2)->data[0] == STATUS_INVALID);
    assert(command(KEY_POWER_OFF, wrong, sizeof wrong)->data[0] == STATUS_INVALID);
    assert(!host.power_timer_live && host.app_event_count == 0 && host.app_post_count == 0 && host.peer_count == 0);

    acquire();
    reset_scene();
    put_rect(1, 10, 5, 20, 5, 9);
    uint32_t one[] = { 1 };
    show(one, 1, 0);
    host.master = master;
    unsigned replies = host.reply_count;
    assert(glassly_command(GLASSLY_CMD, KEY_POWER_OFF, off_payload, sizeof off_payload) == 1);
    host_run_ui();
    assert(host.reply_count == replies + (master ? 1u : 0u));
    if (master) assert(last()->key == KEY_POWER_OFF && last()->len == 1 && last()->data[0] == STATUS_OK);
    assert(host.peer_count == (master ? 1u : 0u));
    if (master) assert(host.peer[0].key == NIMO_MSG_POWER_OFF_RELAY && host.peer[0].len == sizeof off_payload &&
                       !memcmp(host.peer[0].data, off_payload, sizeof off_payload));
    expect_power_off_started(1);

    assert(glassly_input(NIMO_MSG_POWER_OFF_RELAY, off_payload, sizeof off_payload) == 1);
    expect_power_off_started(1);

    unsigned flushes = host.flush_count, wakes = host.wakes;
    host_power_tick();
    assert(host.display_offs == 1 && !nimo_host_display_on);
    host.now += 100;
    host_timer_tick();
    host_power_tick();
    assert(host.display_offs == 1 && host.flush_count == flushes && host.wakes == wakes);
    nimo_host_display_on = 1;
    host_power_tick();
    assert(host.display_offs == 2 && !nimo_host_display_on);

    host.now += 10000;
    host_power_tick();
    expect_power_off_started(2);
    nimo_host_power_state = 0;
    host.now += 10000;
    host_power_tick();
    expect_power_off_started(2);

    host.now += 10000;
    host_power_tick();
    assert(host.power_timer_live);
    host_run_ui();
    assert(!host.power_timer_live && host.app_post_count == 2 && host.app_posts[1].id == NIMO_APP_ARMS_OPENED);
    host.now += 1000;
    host_timer_tick();
    host_timer_tick();
    assert(host.wakes == wakes + 1 && nimo_host_display_on && panel_matches_shadow());
}

static void test_v21_power_off_relay(void)
{
    host_reset(1);
    host.master = 0;
    assert(glassly_input(NIMO_MSG_POWER_OFF_RELAY, 0, 0) == 1 && glassly_input(NIMO_MSG_POWER_OFF_RELAY, off_payload, 2) == 1);
    assert(!host.power_timer_live && host.app_event_count == 0);
    assert(glassly_input(NIMO_MSG_POWER_OFF_RELAY, off_payload, sizeof off_payload) == 1);
    expect_power_off_started(1);
    printf("v21: power off needs its three bytes, reaches the other arm once, keeps the display off, asks again and gives up\n");
}
#endif

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "--scenes")) {
        test_demo_scenes(argv[2], 1);
        test_demo_scenes(argv[2], 0);
        printf("PASS: demo scene replay\n");
        return 0;
    }
    test_plain_commands();
    test_not_owned();
    test_lifecycle(1);
    test_lifecycle(0);
    test_show_eye(1);
    test_show_eye(0);
    test_eye_objects(1);
    test_eye_objects(0);
    test_queue_and_memory();
    test_borrowed_canvas(1);
    test_borrowed_canvas(0);
    test_input_and_brightness();
    test_slave_and_draw();
    test_breadcrumbs();
    test_ancs_relay();
    test_v11_idle_input_and_peer_relay();
    test_v12_head_and_imu();
    test_v13_light();
    test_builtin_text();
    test_v14_dark_and_lease();
    test_v15_eye_panel(1);
    test_v15_eye_panel(0);
#if GLASSLY_CFW_REVISION >= 18
    test_panel_recovery(1);
    test_panel_recovery(0);
#endif
    test_frame_schedule();
#if GLASSLY_CFW_REVISION >= 20
    test_v20_lit_word();
#endif
#if GLASSLY_CFW_REVISION >= 21
    test_v21_power_off(1);
    test_v21_power_off(0);
    test_v21_power_off_relay();
#endif
    printf("PASS: NIMO session host tests\n");
    return 0;
}

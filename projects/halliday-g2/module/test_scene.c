/* Host test: scene files through scene_port into a fake 688x660 page, with a fake clock and heap. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "scene_file.h"
#include "scene_port.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

enum { PW = 688, PH = 660, STRIDE = PW * 3, X0 = 24, Y0 = 90 };
static uint8_t page_bytes[STRIDE * PH];
static uint32_t clock_ms, heap_free = 4u * 1024 * 1024;
static int shows, live_blocks;
static int settled_tag = -1;

static void *os_allocate(void *u, size_t n) { (void)u; live_blocks++; return malloc(n); }
static void os_deallocate(void *u, void *m) { (void)u; live_blocks--; free(m); }
static uint32_t os_free_bytes(void *u) { (void)u; return heap_free; }
static uint32_t os_now(void *u) { (void)u; return clock_ms; }
static void os_show(void *u) { (void)u; shows++; }
static void os_settled(void *u, uint16_t tag) { (void)u; settled_tag = tag; }

static unsigned green(unsigned x, unsigned y) { return page_bytes[(Y0 + y) * STRIDE + (X0 + x) * 3 + 1]; }

static uint8_t *slurp(const char *path, unsigned *n) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    uint8_t *b = malloc(GLF_CAP);
    *n = (unsigned)fread(b, 1, GLF_CAP, f);
    fclose(f);
    return b;
}

static void run_file(struct scene_port *p, const char *path, struct scene_result *r) {
    unsigned n, count = 0;
    uint8_t *file = slurp(path, &n);
    struct glf_header h;
    CHECK(gls_parse(file, n, &h, &count) == 0);
    CHECK(h.total == n);
    scene_run(p, file + GLF_HDR, n - GLF_HDR, count, r);
    free(file);
}

int main(int argc, char **argv) {
    if (argc != 5) { fprintf(stderr, "usage: test_scene scene.gls move.gls stale.gls frame.glf\n"); return 2; }
    struct glf_page page = { page_bytes, sizeof page_bytes, STRIDE, PW, PH, 3 };
    struct scene_os os = { 0, os_allocate, os_deallocate, os_free_bytes, os_now, os_show, os_settled };
    struct scene_port *p = calloc(1, sizeof *p);
    struct scene_result r;
    unsigned n, count = 9;
    struct glf_header h;

    uint8_t *frame = slurp(argv[4], &n);
    CHECK(gls_parse(frame, n, &h, &count) < 0);
    free(frame);
    uint8_t *file = slurp(argv[1], &n);
    CHECK(gls_parse(file, n, &h, &count) == 0);
    CHECK(h.seq == 21 && h.wake == 6 && h.flags == 4 && count == 2);
    CHECK(gls_parse(file, 15, &h, &count) < 0);
    CHECK(glf_parse(file, n, &h) < 0);
    free(file);
    char hex[9];
    gls_hex(hex, (const uint8_t *)"\x00\x9f\xa0\x7b", 4);
    CHECK(strcmp(hex, "009fa07b") == 0);

    memset(page_bytes, 0x55, sizeof page_bytes);
    CHECK(scene_open(p, &os, &page) == 0);
    unsigned dirty = 0;
    for (unsigned i = 0; i < sizeof page_bytes; i++) dirty += page_bytes[i] != 0;
    CHECK(dirty == 0);

    /* scene.gls: RESET, then SHOW a filled gray-15 rect at 100,50 (40x20) under a filled gray-5 rect at 120,60 (40x20). */
    run_file(p, argv[1], &r);
    CHECK(r.status == SCENE_RAN && r.done == 2);
    CHECK(r.reply_len >= 10 && r.reply[0] == 38 && r.reply[1] == 2 && r.reply[2] == 0 && r.reply[3] == 0);
    CHECK(r.reply[4] == 0x35 && r.reply[5] == 0x4e);
    CHECK(shows >= 1);
    CHECK(green(100, 50) == 0xff && green(119, 59) == 0xff && green(139, 50) == 0xff && green(100, 69) == 0xff);
    CHECK(green(120, 60) == 0x55 && green(159, 79) == 0x55);
    CHECK(green(99, 50) == 0 && green(100, 49) == 0 && green(140, 59) == 0 && green(160, 79) == 0 && green(159, 80) == 0);
    CHECK(page_bytes[(Y0 + 50) * STRIDE + (X0 + 100) * 3] == 0 && page_bytes[(Y0 + 50) * STRIDE + (X0 + 100) * 3 + 2] == 0);
    CHECK(!scene_animating(p));

    /* move.gls: a tagged SHOW that glides the gray-15 rect 200 px right over 10 frames of 33 ms. */
    int before = shows;
    run_file(p, argv[2], &r);
    CHECK(r.status == SCENE_RAN && r.done == 1);
    CHECK(scene_animating(p));
    CHECK(settled_tag == -1);
    for (int i = 0; i < 40 && scene_animating(p); i++) { clock_ms += 33; scene_pump(p); }
    CHECK(!scene_animating(p));
    CHECK(shows > before + 5);
    CHECK(settled_tag == 3);
    CHECK(green(300, 50) == 0xff && green(339, 69) == 0xff && green(299, 50) == 0 && green(340, 50) == 0);
    CHECK(green(100, 50) == 0 && green(119, 59) == 0);
    CHECK(green(120, 60) == 0x55 && green(159, 79) == 0x55);

    /* stale.gls: a SHOW from another epoch, then a RESET that must not run. */
    run_file(p, argv[3], &r);
    CHECK(r.status == SCENE_REFUSED && r.done == 0);
    CHECK(r.reply_len >= 10 && r.reply[0] == 38 && r.reply[3] == 1 && r.reply[4] == 0x35 && r.reply[5] == 0x4e);
    CHECK(green(300, 50) == 0xff);

    /* Truncated and malformed batches stop without touching the page. */
    static const uint8_t cut[] = { 9, 0, 41, 0x35, 0x4e };
    scene_run(p, cut, sizeof cut, 1, &r);
    CHECK(r.status == SCENE_TRUNCATED && r.done == 0);
    static const uint8_t unknown[] = { 2, 0, 99, 0 };
    scene_run(p, unknown, sizeof unknown, 1, &r);
    CHECK(r.status == SCENE_MALFORMED && r.done == 0);
    CHECK(green(300, 50) == 0xff);

    /* Without the lease nothing runs, and the pump gives the cache back. */
    p->live = 0;
    run_file(p, argv[2], &r);
    CHECK(r.status == SCENE_NO_LEASE && r.done == 0);
    scene_pump(p);
    scene_close(p);
    CHECK(live_blocks == 0);

    /* A heap without the headroom refuses the cache: the SHOW is answered, not applied. */
    memset(p, 0, sizeof *p);
    heap_free = SCENE_HEADROOM + SCENE_SHADOW_BYTES + 1024;
    CHECK(scene_open(p, &os, &page) == 0);
    heap_free = SCENE_HEADROOM;
    run_file(p, argv[1], &r);
    CHECK(r.status != SCENE_RAN);
    scene_close(p);
    CHECK(live_blocks == 0);
    free(p);

    if (fails) return 1;
    printf("OK\n");
    return 0;
}

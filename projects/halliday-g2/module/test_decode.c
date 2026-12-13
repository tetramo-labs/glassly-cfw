/* Host test: frame.py output through glf_blit and glf_blit_rect into a fake 688x660 page. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "frame_decode.h"

static uint8_t *slurp(const char *path, unsigned *n) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    uint8_t *b = malloc(GLF_PIXELS + 1);
    *n = (unsigned)fread(b, 1, GLF_PIXELS + 1, f);
    fclose(f);
    return b;
}

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(int argc, char **argv) {
    if (argc != 4) { fprintf(stderr, "usage: test_decode frame.glf pixels.raw rect.glf\n"); return 2; }
    unsigned fn, pn;
    uint8_t *frame = slurp(argv[1], &fn), *pix = slurp(argv[2], &pn);
    struct glf_header h;
    CHECK(pn == GLF_PIXELS);
    CHECK(glf_parse(frame, fn, &h) == 0);
    CHECK(h.seq == 7 && h.total == fn && h.wake == 2 && h.flags == 0);
    CHECK(glf_parse(frame, 15, &h) < 0);
    frame[0] = 'X'; CHECK(glf_parse(frame, fn, &h) < 0); frame[0] = 'G';

    enum { PW = 688, PH = 660, STRIDE = PW * 3 };
    uint8_t *fb = malloc(STRIDE * PH + 64);
    memset(fb, 0xAA, STRIDE * PH + 64);
    struct glf_page pg = { fb, STRIDE * PH, STRIDE, PW, PH, 3 };
    CHECK(glf_blit(&pg, frame + GLF_HDR, fn - GLF_HDR) == 0);
    int bad = 0;
    for (unsigned y = 0; y < PH; y++)
        for (unsigned x = 0; x < PW; x++) {
            const uint8_t *p = fb + y * STRIDE + x * 3;
            int in = x >= 24 && x < 24 + GLF_W && y >= 90 && y < 90 + GLF_H;
            uint8_t want = in ? pix[(y - 90) * GLF_W + (x - 24)] : 0;
            if (p[0] || p[1] != want || p[2]) bad++;
        }
    CHECK(bad == 0);
    for (int i = 0; i < 64; i++) CHECK(fb[STRIDE * PH + i] == 0xAA);

    struct glf_page small = { fb, STRIDE * PH - 1, STRIDE, PW, PH, 3 };
    memset(fb, 0x55, 32);
    CHECK(glf_blit(&small, frame + GLF_HDR, fn - GLF_HDR) < 0 && fb[0] == 0x55);

    uint8_t two[] = { 255, 200, 255, 200 };
    glf_blit(&pg, two, sizeof two);
    CHECK(fb[90 * STRIDE + 24 * 3 + 1] == 200 && fb[90 * STRIDE + (24 + 509) * 3 + 1] == 200 && fb[90 * STRIDE + (24 + 510) * 3 + 1] == 0);
    CHECK(fb[91 * STRIDE + 24 * 3 + 1] == 0);

    uint8_t *f565 = calloc(PW * PH, 2);
    struct glf_page p565 = { f565, PW * PH * 2, PW * 2, PW, PH, 2 };
    uint8_t one[] = { 1, 255 };
    CHECK(glf_blit(&p565, one, 2) == 0);
    CHECK(f565[90 * PW * 2 + 24 * 2] == 0xe0 && f565[90 * PW * 2 + 24 * 2 + 1] == 0x07);

    /* A rectangle repaints only its own area of the page and leaves the rest of the frame alone. */
    CHECK(glf_blit(&pg, frame + GLF_HDR, fn - GLF_HDR) == 0);
    unsigned rn;
    uint8_t *rect = slurp(argv[3], &rn);
    struct glf_header rh;
    CHECK(glf_parse(rect, rn, &rh) == 0 && (rh.flags & GLF_RECT) && rh.flags == (GLF_RECT | GLF_HOLD));
    CHECK(glf_parse_rect(rect, rn, &rh) == 0);
    CHECK(rh.seq == 8 && rh.base == 7 && rh.x == 100 && rh.y == 50 && rh.w == 37 && rh.h == 21 && rh.total == rn);
    CHECK(glf_blit_rect(&pg, rh.x, rh.y, rh.w, rh.h, rect + GLF_HDR + GLF_RECT_HDR, rn - GLF_HDR - GLF_RECT_HDR) == 0);
    bad = 0;
    for (unsigned y = 0; y < PH; y++)
        for (unsigned x = 0; x < PW; x++) {
            const uint8_t *p = fb + y * STRIDE + x * 3;
            int in = x >= 24 && x < 24 + GLF_W && y >= 90 && y < 90 + GLF_H;
            unsigned fx = x - 24, fy = y - 90;
            int inside = in && fx >= 100 && fx < 137 && fy >= 50 && fy < 71;
            uint8_t want = inside ? (uint8_t)((fx - 100 + (fy - 50) * 37) % 3 ? 0x40 : 0xF0) : in ? pix[fy * GLF_W + fx] : 0;
            if (p[0] || p[1] != want || p[2]) bad++;
        }
    CHECK(bad == 0);
    for (int i = 0; i < 64; i++) CHECK(fb[STRIDE * PH + i] == 0xAA);

    /* Runs shorter than the rectangle leave the rest of it black; runs past it are ignored. */
    uint8_t shortrun[] = { 3, 0x80 };
    CHECK(glf_blit_rect(&pg, 0, 0, 2, 2, shortrun, 2) == 0);
    CHECK(fb[90 * STRIDE + 24 * 3 + 1] == 0x80 && fb[90 * STRIDE + 25 * 3 + 1] == 0x80);
    CHECK(fb[91 * STRIDE + 24 * 3 + 1] == 0x80 && fb[91 * STRIDE + 25 * 3 + 1] == 0);
    CHECK(fb[90 * STRIDE + 26 * 3 + 1] == pix[2] && fb[92 * STRIDE + 24 * 3 + 1] == pix[2 * GLF_W]);
    uint8_t longrun[] = { 255, 0x70 };
    CHECK(glf_blit_rect(&pg, 638, 479, 2, 1, longrun, 2) == 0);
    CHECK(fb[(90 + 479) * STRIDE + (24 + 639) * 3 + 1] == 0x70 && fb[(90 + 479) * STRIDE + (24 + 640) * 3 + 1] == 0);

    /* A rectangle that leaves the frame is refused without writing. */
    memset(fb, 0x55, 32);
    CHECK(glf_blit_rect(&pg, 639, 0, 2, 1, longrun, 2) < 0 && glf_blit_rect(&pg, 0, 479, 1, 2, longrun, 2) < 0);
    CHECK(glf_blit_rect(&pg, 640, 0, 1, 1, longrun, 2) < 0 && glf_blit_rect(&pg, 0, 0, 0, 1, longrun, 2) < 0);
    CHECK(fb[0] == 0x55);
    uint8_t off[28];
    memcpy(off, rect, 28);
    off[20] = 0x7f; off[21] = 0x02; off[24] = 1;
    CHECK(glf_parse(off, 28, &rh) == 0 && glf_parse_rect(off, 28, &rh) == 0);
    off[24] = 2;
    CHECK(glf_parse_rect(off, 28, &rh) < 0);
    CHECK(glf_parse_rect(rect, 27, &rh) < 0);

    printf(fails ? "FAILED\n" : "OK\n");
    return fails != 0;
}

/* Host test: frame.py output through glf_blit into a fake 688x660 page. */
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
    if (argc != 3) { fprintf(stderr, "usage: test_decode frame.glf pixels.raw\n"); return 2; }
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

    printf(fails ? "FAILED\n" : "OK\n");
    return fails != 0;
}

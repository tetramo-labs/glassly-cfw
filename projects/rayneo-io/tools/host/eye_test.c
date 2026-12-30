#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cfw.h"

static customCfwContext ctx;
customCfwContext *cfw_ctx_peek(void) { return &ctx; }
void cfw_zero(void *p, uint32_t n) { memset(p, 0, n); }
void cfw_post_wake(customCfwContext *c) { (void)c; }
int cfw_uplink_push(customCfwContext *c, const uint8_t *d, uint8_t n) { (void)c; (void)d; (void)n; return 1; }

#include "disp.c"

static uint8_t *eye[2];

static int row_matches(const uint8_t *buf, const uint8_t *canvas, uint32_t y) {
    const uint8_t *row = buf + y * G4_STRIDE + G4_MARGIN;
    const uint8_t *src = canvas + y * CFW_W;
    for (uint32_t x = 0; x < CFW_W; x += 2)
        if (row[x / 2] != (uint8_t)((src[x] & 0xf0) | (src[x + 1] >> 4))) return 0;
    return 1;
}

static int shows(unsigned e, const uint8_t *canvas) {
    for (uint32_t y = 0; y < CFW_H; y++) if (!row_matches(eye[e], canvas, y)) return 0;
    return 1;
}

static int black(unsigned e) {
    for (uint32_t i = 0; i < G4_SIZE; i++) if (eye[e][i]) return 0;
    return 1;
}

static void compose(void) {
    disp_compose_eyes(&ctx, eye);
}

int main(void) {
    uint8_t *canvas[2];
    for (unsigned e = 0; e < 2; e++) {
        eye[e] = malloc(G4_SIZE);
        memset(eye[e], 0x5a, G4_SIZE);
        canvas[e] = malloc((size_t)CFW_W * CFW_H);
        for (uint32_t i = 0; i < (uint32_t)CFW_W * CFW_H; i++) canvas[e][i] = (uint8_t)(e ? 0xf0 : (i * 37u) | 0x80);
        ctx.lens[e].canvas = canvas[e];
    }

    puts("both eyes show their own lens by default");
    ctx.disp_clear = 1;
    compose();
    assert(shows(0, canvas[0]) && shows(1, canvas[1]) && ctx.eyes_blank == 0);

    puts("EYES right blanks the left eye and keeps the right");
    cfw_disp_eyes(&ctx, EYES_RIGHT);
    assert(ctx.eyes == EYES_RIGHT && ctx.disp_dirty);
    compose();
    assert(black(0) && shows(1, canvas[1]) && ctx.eyes_blank == EYES_LEFT);

    puts("a black eye is not rewritten every frame, only after a clear");
    eye[0][G4_STRIDE] = 0x77;
    compose();
    assert(eye[0][G4_STRIDE] == 0x77);
    ctx.disp_clear = 1;
    compose();
    assert(black(0) && shows(1, canvas[1]));

    puts("EYES left swaps the sides");
    cfw_disp_eyes(&ctx, EYES_LEFT);
    compose();
    assert(shows(0, canvas[0]) && black(1) && ctx.eyes_blank == EYES_RIGHT);

    puts("a lit eye without a canvas shows the other lens, the dark one stays black");
    ctx.lens[0].canvas = NULL;
    compose();
    assert(shows(0, canvas[1]) && black(1));
    ctx.lens[0].canvas = canvas[0];

    puts("0 and bits outside the two eyes mean both");
    cfw_disp_eyes(&ctx, 0);
    assert(ctx.eyes == EYES_BOTH);
    compose();
    assert(shows(0, canvas[0]) && shows(1, canvas[1]) && ctx.eyes_blank == 0);
    cfw_disp_eyes(&ctx, 0xfc);
    assert(ctx.eyes == EYES_BOTH);
    ctx.eyes = 0;
    assert(disp_lit_eyes(&ctx) == EYES_BOTH);

    puts("depth shifts an eye by whole bytes inside its margin, and only while the display is in a depth mode");
    assert(disp_eye_shift(2, 8) == 4 && disp_eye_shift(3, -8) == -4);
    assert(disp_eye_shift(3, 1) == 0 && disp_eye_shift(3, -1) == 0);
    assert(disp_eye_shift(3, 127) == 16 && disp_eye_shift(3, -128) == -16);
    assert(disp_eye_shift(0, 8) == 0 && disp_eye_shift(1, -8) == 0);

    puts("eyes: per-eye blanking, no rewrite of a black eye, side swap, canvas fallback, mask bounds and depth shift passed");
    for (unsigned e = 0; e < 2; e++) { free(eye[e]); free(canvas[e]); }
    return 0;
}

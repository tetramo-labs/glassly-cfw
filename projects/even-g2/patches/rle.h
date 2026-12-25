#pragma once
#include <stdint.h>

typedef struct {
    uint8_t *base;
    uint32_t stride;
    uint32_t rowbytes;
    uint32_t rows;
    uint32_t r;
    uint32_t bpos;
    uint32_t hi;
    uint32_t left;
    uint32_t st;
    uint32_t cnt;
    uint8_t  color;
    uint8_t  err;
} rle_state;

static void rle_init(rle_state *s, uint8_t *base, uint32_t stride, uint32_t rowbytes, uint32_t rows);
static void rle_emit(rle_state *s, uint8_t v, uint32_t n);
static void rle_feed(rle_state *s, const uint8_t *p, uint32_t n);
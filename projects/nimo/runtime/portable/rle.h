#ifndef MEMOMIND_PORTABLE_RLE_H
#define MEMOMIND_PORTABLE_RLE_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *pixels;
    size_t bytes;
    uint32_t rowbytes, rows, stride;
} mm_rle_surface;
enum { MM_RLE_OK=0, MM_RLE_TARGET=-1, MM_RLE_MESSAGE=-2,
       MM_RLE_CAPACITY=-3, MM_RLE_ALIAS=-4 };
int mm_rle_validate(const uint8_t *src, size_t length, uint32_t expected_pixels);
int mm_rle_surface_validate(const mm_rle_surface *surface);
int mm_rle_decode(const mm_rle_surface *surface, const uint8_t *src, size_t length);
int mm_rle_decode_window(const mm_rle_surface *,uint32_t x_byte,uint32_t y,
                         uint32_t rowbytes,uint32_t rows,const uint8_t *,size_t);
int mm_rle_encode(const mm_rle_surface *surface, uint8_t *dst, size_t capacity,
                  size_t *written);
#endif

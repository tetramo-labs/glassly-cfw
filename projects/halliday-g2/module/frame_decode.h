#ifndef GLF_DECODE_H
#define GLF_DECODE_H
#include <stdint.h>

#define GLF_W 640u
#define GLF_H 480u
#define GLF_PIXELS (GLF_W * GLF_H)
#define GLF_HDR 16u
#define GLF_CAP 262144u
#define GLF_RELEASE 1u
#define GLF_NOLOCK 2u
#define GLF_HOLD 4u
#define GLF_KEEP 8u
#define GLF_RECT 16u
#define GLF_RECT_HDR 12u

/* A GLF_RECT file repaints only x, y, w, h of the frame whose sequence is base; its run-length data follows GLF_RECT_HDR more bytes. */
struct glf_header { uint32_t seq, total, base; uint16_t x, y, w, h; uint8_t wake, flags; };

/* bytes is 2 (RGB565, green only) or 3 (RGB24, green is the middle byte). */
struct glf_page { uint8_t *base; unsigned length, stride, width, height, bytes; };

static inline uint32_t glf_u32(const uint8_t *p) {
    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline int glf_parse(const uint8_t *b, unsigned got, struct glf_header *h) {
    if (got < GLF_HDR || b[0] != 'G' || b[1] != 'L' || b[2] != 'F' || b[3] != '1') return -1;
    h->seq = glf_u32(b + 4);
    h->total = glf_u32(b + 8);
    h->wake = b[12];
    h->flags = b[13];
    if (h->total < GLF_HDR || h->total > GLF_CAP) return -1;
    h->base = 0; h->x = 0; h->y = 0; h->w = GLF_W; h->h = GLF_H;
    return 0;
}

static inline unsigned glf_u16(const uint8_t *p) { return p[0] | ((unsigned)p[1] << 8); }

/* Fills the rectangle of a GLF_RECT file from the GLF_RECT_HDR bytes that follow its header. */
static inline int glf_parse_rect(const uint8_t *b, unsigned got, struct glf_header *h) {
    if (got < GLF_HDR + GLF_RECT_HDR || h->total < GLF_HDR + GLF_RECT_HDR) return -1;
    h->base = glf_u32(b + 16);
    h->x = (uint16_t)glf_u16(b + 20); h->y = (uint16_t)glf_u16(b + 22);
    h->w = (uint16_t)glf_u16(b + 24); h->h = (uint16_t)glf_u16(b + 26);
    if (!h->w || !h->h || h->x >= GLF_W || h->y >= GLF_H || h->w > GLF_W - h->x || h->h > GLF_H - h->y) return -1;
    return 0;
}

static inline int glf_page_ok(const struct glf_page *pg) {
    if (!pg->base || (pg->bytes != 2 && pg->bytes != 3)) return 0;
    if (pg->width < GLF_W || pg->height < GLF_H) return 0;
    if (pg->stride < pg->width * pg->bytes) return 0;
    if ((uint64_t)pg->stride * pg->height > pg->length) return 0;
    return 1;
}

/* Clears rx, ry, rw, rh of the centred 640x480 area, then paints the RLE into it row by row.
 * Returns -1 without writing when the page cannot hold the area or the rectangle leaves it. */
static inline int glf_blit_rect(const struct glf_page *pg, unsigned rx, unsigned ry, unsigned rw, unsigned rh,
                                const uint8_t *rle, unsigned n) {
    if (!glf_page_ok(pg)) return -1;
    if (!rw || !rh || rx >= GLF_W || ry >= GLF_H || rw > GLF_W - rx || rh > GLF_H - ry) return -1;
    unsigned x0 = (pg->width - GLF_W) / 2 + rx, y0 = (pg->height - GLF_H) / 2 + ry;
    for (unsigned r = 0; r < rh; r++) {
        uint8_t *row = pg->base + (y0 + r) * pg->stride + x0 * pg->bytes;
        for (unsigned i = 0, e = rw * pg->bytes; i < e; i++) row[i] = 0;
    }
    unsigned x = 0, y = 0, done = 0, all = rw * rh;
    for (unsigned i = 0; i + 1 < n && done < all; i += 2) {
        unsigned count = rle[i], v = rle[i + 1];
        while (count && done < all) {
            if (v) {
                uint8_t *px = pg->base + (y0 + y) * pg->stride + (x0 + x) * pg->bytes;
                if (pg->bytes == 3) px[1] = (uint8_t)v;
                else { unsigned g = (v >> 2) << 5; px[0] = (uint8_t)g; px[1] = (uint8_t)(g >> 8); }
            }
            count--; done++;
            if (++x == rw) { x = 0; y++; }
        }
    }
    return 0;
}

/* Clears the whole page, then paints the RLE into the centred 640x480 area.
 * Returns -1 without writing when the page cannot hold that area. */
static inline int glf_blit(const struct glf_page *pg, const uint8_t *rle, unsigned n) {
    if (!glf_page_ok(pg)) return -1;
    for (unsigned i = 0, e = pg->stride * pg->height; i < e; i++) pg->base[i] = 0;
    return glf_blit_rect(pg, 0, 0, GLF_W, GLF_H, rle, n);
}
#endif

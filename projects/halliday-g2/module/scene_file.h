#ifndef GLS_FILE_H
#define GLS_FILE_H
#include "frame_decode.h"

/* A scene file is a frame file with the magic "GLS1" and, in the header's byte 14, how many scene messages follow it.
 * Each message is a little-endian u16 length and that many bytes: one message of the retained scene protocol
 * (../../even-g2/patches/scene.c), starting with its mode byte. */
static inline int gls_parse(const uint8_t *b, unsigned got, struct glf_header *h, unsigned *count) {
    if (got < GLF_HDR || b[0] != 'G' || b[1] != 'L' || b[2] != 'S' || b[3] != '1') return -1;
    h->seq = glf_u32(b + 4);
    h->total = glf_u32(b + 8);
    h->wake = b[12];
    h->flags = b[13];
    *count = b[14];
    if (h->total < GLF_HDR || h->total > GLF_CAP) return -1;
    h->base = 0; h->x = 0; h->y = 0; h->w = GLF_W; h->h = GLF_H;
    return 0;
}

/* Writes n bytes as 2n lowercase hex digits and a NUL. */
static inline void gls_hex(char *out, const uint8_t *in, unsigned n) {
    static const char digits[] = "0123456789abcdef";
    for (unsigned i = 0; i < n; i++) { *out++ = digits[in[i] >> 4]; *out++ = digits[in[i] & 15]; }
    *out = 0;
}
#endif

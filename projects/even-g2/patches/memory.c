#include "memory.h"
#include <stdint.h>

__attribute__((noinline, no_builtin("memcpy", "memmove")))
void *memcpy(void *restrict dst, const void *restrict src, size_t size) {
    uint8_t *d = dst;
    const uint8_t *s = src;
    if ((((uintptr_t)d ^ (uintptr_t)s) & 3u) == 0) {
        #pragma clang loop unroll(disable)
        while (size && ((uintptr_t)d & 3u)) {
            *d++ = *s++;
            --size;
        }
        #pragma clang loop unroll(disable)
        while (size >= 16) {
            __builtin_memcpy_inline(__builtin_assume_aligned(d, 4),
                                    __builtin_assume_aligned(s, 4), 16);
            d += 16;
            s += 16;
            size -= 16;
        }
        #pragma clang loop unroll(disable)
        while (size >= 4) {
            __builtin_memcpy_inline(__builtin_assume_aligned(d, 4),
                                    __builtin_assume_aligned(s, 4), 4);
            d += 4;
            s += 4;
            size -= 4;
        }
    }
    #pragma clang loop unroll(disable)
    while (size) {
        *d++ = *s++;
        --size;
    }
    return dst;
}

__attribute__((noinline, no_builtin("memcpy", "memmove")))
void *memmove(void *dst, const void *src, size_t size) {
    uint8_t *d = dst;
    const uint8_t *s = src;
    uintptr_t da = (uintptr_t)d, sa = (uintptr_t)s;
    if (!size || d == s) return dst;
    if ((da < sa ? sa - da : da - sa) >= size)
        return memcpy(dst, src, size);

    if (da < sa) {
        if (((da ^ sa) & 3u) == 0) {
            #pragma clang loop unroll(disable)
            while (size && ((uintptr_t)d & 3u)) {
                *d++ = *s++;
                --size;
            }
            #pragma clang loop unroll(disable)
            while (size >= 4) {
                __builtin_memcpy_inline(__builtin_assume_aligned(d, 4),
                                        __builtin_assume_aligned(s, 4), 4);
                d += 4;
                s += 4;
                size -= 4;
            }
        }
        #pragma clang loop unroll(disable)
        while (size) {
            *d++ = *s++;
            --size;
        }
    } else {
        d += size;
        s += size;
        if (((da ^ sa) & 3u) == 0) {
            #pragma clang loop unroll(disable)
            while (size && ((uintptr_t)d & 3u)) {
                *--d = *--s;
                --size;
            }
            #pragma clang loop unroll(disable)
            while (size >= 4) {
                d -= 4;
                s -= 4;
                __builtin_memcpy_inline(__builtin_assume_aligned(d, 4),
                                        __builtin_assume_aligned(s, 4), 4);
                size -= 4;
            }
        }
        #pragma clang loop unroll(disable)
        while (size) {
            *--d = *--s;
            --size;
        }
    }
    return dst;
}

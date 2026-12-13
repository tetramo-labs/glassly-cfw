/* The copies and clears the compiler emits calls for when it builds the scene core for ARM. The volatile stores
 * keep these loops from being turned back into calls to themselves. */
#include <stddef.h>

void __aeabi_memcpy(void *to, const void *from, size_t n) {
    volatile unsigned char *d = to;
    const unsigned char *s = from;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
}

void __aeabi_memcpy4(void *to, const void *from, size_t n) { __aeabi_memcpy(to, from, n); }
void __aeabi_memcpy8(void *to, const void *from, size_t n) { __aeabi_memcpy(to, from, n); }

void __aeabi_memset(void *to, size_t n, int value) {
    volatile unsigned char *d = to;
    for (size_t i = 0; i < n; i++) d[i] = (unsigned char)value;
}

void __aeabi_memset4(void *to, size_t n, int value) { __aeabi_memset(to, n, value); }
void __aeabi_memset8(void *to, size_t n, int value) { __aeabi_memset(to, n, value); }
void __aeabi_memclr(void *to, size_t n) { __aeabi_memset(to, n, 0); }
void __aeabi_memclr4(void *to, size_t n) { __aeabi_memset(to, n, 0); }
void __aeabi_memclr8(void *to, size_t n) { __aeabi_memset(to, n, 0); }

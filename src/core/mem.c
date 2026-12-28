/* KAM: the functions that a compiler may call in freestanding code, for
 * example to copy a struct. The host tests take those of the C library. */

#include "kam/types.h"

#if !__STDC_HOSTED__

/* no_builtin: the loop must not become a call of the function itself. */
#define KAM_PLAIN __attribute__((no_builtin))

void *memcpy(void *dst, const void *src, kam_usize n);
void *memset(void *dst, int value, kam_usize n);
void *memmove(void *dst, const void *src, kam_usize n);

KAM_PLAIN void *memcpy(void *dst, const void *src, kam_usize n) {
    kam_u8 *d = (kam_u8 *)dst;
    const kam_u8 *s = (const kam_u8 *)src;
    while (n-- > 0)
        *d++ = *s++;
    return dst;
}

KAM_PLAIN void *memmove(void *dst, const void *src, kam_usize n) {
    kam_u8 *d = (kam_u8 *)dst;
    const kam_u8 *s = (const kam_u8 *)src;
    if (d <= s)
        return memcpy(dst, src, n); /* from the start on */
    while (n-- > 0)
        d[n] = s[n];
    return dst;
}

KAM_PLAIN void *memset(void *dst, int value, kam_usize n) {
    kam_u8 *d = (kam_u8 *)dst;
    while (n-- > 0)
        *d++ = (kam_u8)value;
    return dst;
}

#endif

/* KAM: what the libraries want from the C library. src/core/mem.c has the
 * functions. */
#ifndef KAM_SHIM_STRING_H
#define KAM_SHIM_STRING_H

#include <stddef.h>

void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
void *memset(void *dst, int value, size_t n);

#endif

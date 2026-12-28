/* KAM: there is no heap. The code that would use it is never reached, because
 * src/core/unpack.c hands static memory to the libraries. */
#ifndef KAM_SHIM_STDLIB_H
#define KAM_SHIM_STDLIB_H

#include <stddef.h>

#define malloc(n) ((void)(n), (void *)0)
#define calloc(n, size) ((void)(n), (void)(size), (void *)0)
#define free(p) ((void)(p))

#endif

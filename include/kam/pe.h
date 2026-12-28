#ifndef KAM_PE_H
#define KAM_PE_H

/* Find a section of a PE file without loading the file. */

#include "types.h"

/* Read n bytes from at. 0 = ok. */
typedef int (*kam_pe_read_fn)(void *ctx, kam_u64 at, void *dst, kam_usize n);

typedef struct kam_pe {
    kam_pe_read_fn read;
    void *ctx;
    kam_u64 size;     /* of the file */
    kam_u64 table;    /* set by kam_pe_open */
    kam_u32 sections;
} kam_pe_t;

/* The caller sets read, ctx and size. 1 = this is a PE file. */
int kam_pe_open(kam_pe_t *pe);

/* The content of section name, in the file. Kernels with several profiles
 * start the sections of a profile with ".profile": only the part before it
 * counts. 0 = no such section. */
int kam_pe_section(const kam_pe_t *pe, const char *name, kam_u64 *at,
                   kam_u64 *n);

#endif

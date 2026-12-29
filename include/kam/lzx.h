#ifndef KAM_LZX_H
#define KAM_LZX_H

/* LZX as WIM files use it: pieces of up to 32KB, each one by itself. */

#include "types.h"

#define KAM_LZX_CHUNK 32768u
#define KAM_LZX_MAIN 496u  /* 256 bytes, 30 ranges of distances * 8 */
#define KAM_LZX_LONG 249u  /* lengths above the short ones */

/* Codes of up to 16 bits: how many of each length, and their symbols. */
typedef struct kam_lzx_code {
    kam_u16 count[17];
    kam_u16 symbol[KAM_LZX_MAIN];
} kam_lzx_code_t;

typedef struct kam_lzx {
    const kam_u8 *in;
    kam_usize len, at;
    kam_u32 bits; /* the next ones, the first at the top */
    kam_u32 have;
    int broken; /* the input was too short, or made no sense */
    kam_u32 old[3]; /* the last distances */
    kam_u8 main_len[KAM_LZX_MAIN];
    kam_u8 long_len[KAM_LZX_LONG];
    kam_lzx_code_t main, longer, small;
} kam_lzx_t;

/* Unpack exactly n bytes, n <= KAM_LZX_CHUNK. z is work space. 0 = ok. */
int kam_lzx_unpack(kam_lzx_t *z, const kam_u8 *in, kam_usize len, kam_u8 *out,
                   kam_usize n);

#endif

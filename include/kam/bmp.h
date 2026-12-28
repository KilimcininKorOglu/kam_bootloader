#ifndef KAM_BMP_H
#define KAM_BMP_H

/* Pictures in the BMP format without compression, 24 or 32 bits for each
 * pixel. The file is untrusted input. */

#include "types.h"

#define KAM_BMP_SIDE 4096u        /* pixels */
#define KAM_BMP_BYTES (16u << 20) /* largest file */

typedef struct kam_bmp {
    const kam_u8 *pixels;
    kam_u32 w, h;
    kam_u32 stride; /* bytes of a row */
    kam_u32 depth;  /* bytes of a pixel */
    int down;       /* the first row is the top one */
} kam_bmp_t;

/* file must stay in memory. 0 = this is no such picture. */
int kam_bmp_open(kam_bmp_t *b, const kam_u8 *file, kam_usize n);

/* The color 0xRRGGBB of a pixel inside of the picture, from the top left. */
kam_u32 kam_bmp_at(const kam_bmp_t *b, kam_u32 x, kam_u32 y);

#endif

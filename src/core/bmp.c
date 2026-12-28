/* KAM: BMP pictures, written from the BITMAPFILEHEADER and BITMAPINFOHEADER
 * pages of the Windows documentation. */

#include "kam/bmp.h"
#include "kam/blk.h" /* kam_le32 */

#define KAM_BMP_HEAD 54u /* both headers */
#define KAM_BMP_RGB 0u
#define KAM_BMP_BITFIELDS 3u

/* 32-bit files may name the place of each color. Only the usual one. */
static int kam_bmp_masks_ok(const kam_u8 *f, kam_usize n) {
    return n >= KAM_BMP_HEAD + 12 && kam_le32(f + 54) == 0xFF0000u &&
           kam_le32(f + 58) == 0xFF00u && kam_le32(f + 62) == 0xFFu;
}

static int kam_bmp_kind_ok(const kam_u8 *f, kam_usize n) {
    kam_u32 bits = kam_le16(f + 28), packing = kam_le32(f + 30);
    if (f[0] != 'B' || f[1] != 'M' || kam_le32(f + 14) < 40 ||
        kam_le16(f + 26) != 1)
        return 0;
    if (packing == KAM_BMP_BITFIELDS)
        return bits == 32 && kam_bmp_masks_ok(f, n);
    return packing == KAM_BMP_RGB && (bits == 24 || bits == 32);
}

static int kam_side_ok(kam_u32 v) {
    return v >= 1 && v <= KAM_BMP_SIDE;
}

int kam_bmp_open(kam_bmp_t *b, const kam_u8 *file, kam_usize n) {
    kam_u64 at;
    if (n < KAM_BMP_HEAD || n > KAM_BMP_BYTES || !kam_bmp_kind_ok(file, n))
        return 0;
    at = kam_le32(file + 10);
    b->w = kam_le32(file + 18);
    b->h = kam_le32(file + 22);
    b->down = b->h >> 31 != 0; /* a negative height */
    if (b->down)
        b->h = 0u - b->h;
    if (!kam_side_ok(b->w) || !kam_side_ok(b->h))
        return 0;
    b->depth = kam_le16(file + 28) / 8;
    b->stride = (b->w * b->depth + 3) & ~3u;
    if (at < KAM_BMP_HEAD || at + (kam_u64)b->stride * b->h > n)
        return 0;
    b->pixels = file + at;
    return 1;
}

kam_u32 kam_bmp_at(const kam_bmp_t *b, kam_u32 x, kam_u32 y) {
    kam_u32 row = b->down ? y : b->h - 1 - y;
    const kam_u8 *p =
        b->pixels + (kam_usize)row * b->stride + (kam_usize)x * b->depth;
    return (kam_u32)p[0] | (kam_u32)p[1] << 8 | (kam_u32)p[2] << 16;
}

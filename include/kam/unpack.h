#ifndef KAM_UNPACK_H
#define KAM_UNPACK_H

/* The compressed data of btrfs, unpacked in memory. No allocation: the work
 * memory is static, so one call runs at a time. The input is hostile. */

#include "types.h"

/* The numbers that btrfs has for them. */
typedef enum kam_pack {
    KAM_PACK_NONE,
    KAM_PACK_ZLIB,
    KAM_PACK_LZO,
    KAM_PACK_ZSTD
} kam_pack_t;

#define KAM_UNPACK_FAILED (~(kam_usize)0)

/* Unpack n bytes to dst, which has room for cap. Bytes behind the end of the
 * packed data do not matter. Returns how many bytes came out. sector: size of
 * the pieces that btrfs packs with LZO. */
kam_usize kam_unpack(kam_pack_t kind, const kam_u8 *src, kam_usize n,
                     kam_u8 *dst, kam_usize cap, kam_u32 sector);

/* One LZO1X stream. */
kam_usize kam_unlzo(const kam_u8 *src, kam_usize n, kam_u8 *dst,
                    kam_usize cap);

#endif

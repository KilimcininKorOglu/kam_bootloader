/* KAM: zlib and zstd through the libraries in third_party, and an LZO1X
 * decoder written from the description of the stream in the documentation of
 * Linux (Documentation/staging/lzo.rst). */

#include "kam/unpack.h"
#include "kam/blk.h" /* kam_le16, kam_le32 */

#define ZSTD_STATIC_LINKING_ONLY
#include "zstd.h"
#define ZLIB_CONST
#include "zlib.h"

/* ---------------- zlib ---------------- */

#define KAM_ZLIB_MEMORY 0xC000u /* its state, and a window of 32KB */

static kam_u64 kam_zlib_memory[KAM_ZLIB_MEMORY / 8];
static kam_usize kam_zlib_used;

static voidpf kam_zlib_alloc(voidpf ctx, uInt items, uInt size) {
    kam_usize n = ((kam_usize)items * size + 15) & ~(kam_usize)15;
    kam_u8 *p = (kam_u8 *)kam_zlib_memory + kam_zlib_used;
    (void)ctx;
    if (n > KAM_ZLIB_MEMORY - kam_zlib_used)
        return Z_NULL;
    kam_zlib_used += n;
    return p;
}

static void kam_zlib_free(voidpf ctx, voidpf p) {
    (void)ctx;
    (void)p;
}

/* A full dst is no error: a short extent is packed with what follows it. */
static kam_usize kam_unzlib(const kam_u8 *src, kam_usize n, kam_u8 *dst,
                            kam_usize cap) {
    z_stream z;
    int r;
    kam_zlib_used = 0;
    z.next_in = src;
    z.avail_in = (uInt)n;
    z.next_out = dst;
    z.avail_out = (uInt)cap;
    z.zalloc = kam_zlib_alloc;
    z.zfree = kam_zlib_free;
    z.opaque = Z_NULL;
    if (inflateInit(&z) != Z_OK)
        return KAM_UNPACK_FAILED;
    r = inflate(&z, Z_FINISH);
    if (r != Z_STREAM_END && !(r == Z_BUF_ERROR && z.avail_out == 0))
        return KAM_UNPACK_FAILED;
    return cap - z.avail_out;
}

/* ---------------- zstd ---------------- */

#define KAM_ZSTD_MEMORY 0x18000u /* more than ZSTD_estimateDCtxSize */

static kam_u64 kam_zstd_memory[KAM_ZSTD_MEMORY / 8];

static kam_usize kam_unzstd(const kam_u8 *src, kam_usize n, kam_u8 *dst,
                            kam_usize cap) {
    ZSTD_DCtx *ctx = ZSTD_initStaticDCtx(kam_zstd_memory, KAM_ZSTD_MEMORY);
    kam_usize size = ZSTD_findFrameCompressedSize(src, n);
    kam_usize r;
    if (!ctx || ZSTD_isError(size))
        return KAM_UNPACK_FAILED;
    r = ZSTD_decompressDCtx(ctx, dst, cap, src, size);
    return ZSTD_isError(r) ? KAM_UNPACK_FAILED : r;
}

/* ---------------- lzo ---------------- */

typedef struct kam_lzo {
    const kam_u8 *in, *in_end;
    kam_u8 *start, *out, *out_end;
    kam_u32 state; /* literals of the last instruction, 4 = more than 3 */
    int failed;
} kam_lzo_t;

static kam_u32 kam_lzo_byte(kam_lzo_t *z) {
    if (z->in == z->in_end) {
        z->failed = 1;
        return 1; /* not 0, which would mean one more byte in a length */
    }
    return *z->in++;
}

static void kam_lzo_literals(kam_lzo_t *z, kam_usize n) {
    if (n > (kam_usize)(z->in_end - z->in) ||
        n > (kam_usize)(z->out_end - z->out)) {
        z->failed = 1;
        return;
    }
    while (n-- > 0)
        *z->out++ = *z->in++;
}

/* Bytes that came out before, perhaps only just now: the two may overlap. */
static void kam_lzo_match(kam_lzo_t *z, kam_usize distance, kam_usize n) {
    if (distance > (kam_usize)(z->out - z->start) ||
        n > (kam_usize)(z->out_end - z->out)) {
        z->failed = 1;
        return;
    }
    for (; n > 0; n--, z->out++)
        *z->out = *(z->out - distance);
}

/* A length in the low bits of the instruction, or when they are 0, in the
 * bytes that follow. */
static kam_usize kam_lzo_length(kam_lzo_t *z, kam_u32 bits, kam_u32 max) {
    kam_usize n = max;
    kam_u32 more;
    if (bits)
        return bits;
    while ((more = kam_lzo_byte(z)) == 0)
        n += 255;
    return n + more;
}

/* Instructions 16..63: the distance stands in two more bytes. 0 = the end of
 * the stream. */
static int kam_lzo_far(kam_lzo_t *z, kam_u32 op) {
    int near = op >= 32;
    kam_usize n = 2 + (near ? kam_lzo_length(z, op & 31, 31)
                            : kam_lzo_length(z, op & 7, 7));
    kam_u32 low = kam_lzo_byte(z);
    kam_u32 word = low | kam_lzo_byte(z) << 8;
    kam_usize distance = word >> 2;
    if (near) {
        distance += 1;
    } else {
        distance += 16384 + ((op & 8) << 11);
        if (distance == 16384)
            return 0;
    }
    kam_lzo_match(z, distance, n);
    z->state = word & 3;
    kam_lzo_literals(z, z->state);
    return 1;
}

/* Instructions 64..255, and 0..15 behind literals. */
static void kam_lzo_close(kam_lzo_t *z, kam_u32 op) {
    kam_usize high = kam_lzo_byte(z);
    if (op >= 64)
        kam_lzo_match(z, (high << 3) + (op >> 2 & 7) + 1, (op >> 5) + 1);
    else if (z->state == 4)
        kam_lzo_match(z, (high << 2) + (op >> 2) + 2049, 3);
    else
        kam_lzo_match(z, (high << 2) + (op >> 2) + 1, 2);
    z->state = op & 3;
    kam_lzo_literals(z, z->state);
}

/* 0 = that was the last instruction. */
static int kam_lzo_step(kam_lzo_t *z) {
    kam_u32 op = kam_lzo_byte(z);
    if (op >= 16 && op < 64)
        return kam_lzo_far(z, op);
    if (op < 16 && z->state == 0) {
        kam_lzo_literals(z, 3 + kam_lzo_length(z, op, 15));
        z->state = 4;
    } else {
        kam_lzo_close(z, op);
    }
    return 1;
}

kam_usize kam_unlzo(const kam_u8 *src, kam_usize n, kam_u8 *dst,
                    kam_usize cap) {
    kam_lzo_t z;
    z.in = src;
    z.in_end = src + n;
    z.start = z.out = dst;
    z.out_end = dst + cap;
    z.state = 0;
    z.failed = 0;
    if (n > 0 && src[0] > 17) { /* the first byte may be a literal count */
        kam_u32 count = kam_lzo_byte(&z) - 17;
        kam_lzo_literals(&z, count);
        z.state = count < 4 ? count : 4;
    }
    while (!z.failed && kam_lzo_step(&z)) {
    }
    return z.failed ? KAM_UNPACK_FAILED : (kam_usize)(z.out - dst);
}

/* btrfs packs sector by sector: the size of everything, then before each
 * piece its size. Such a number never goes over the end of a sector. */
static kam_usize kam_unlzo_pieces(const kam_u8 *src, kam_usize n, kam_u8 *dst,
                                  kam_usize cap, kam_u32 sector) {
    kam_usize at = 4, done = 0, total;
    if (n < 4)
        return KAM_UNPACK_FAILED;
    total = kam_le32(src);
    if (total > n)
        return KAM_UNPACK_FAILED;
    while (at < total && done < cap) {
        kam_usize room = cap - done < sector ? cap - done : sector;
        kam_usize size, got;
        if (sector - at % sector < 4)
            at += sector - at % sector;
        if (at + 4 > total)
            break;
        size = kam_le32(src + at);
        at += 4;
        if (size > total - at)
            return KAM_UNPACK_FAILED;
        got = kam_unlzo(src + at, size, dst + done, room);
        if (got == KAM_UNPACK_FAILED)
            return KAM_UNPACK_FAILED;
        done += got;
        at += size;
    }
    return done;
}

kam_usize kam_unpack(kam_pack_t kind, const kam_u8 *src, kam_usize n,
                     kam_u8 *dst, kam_usize cap, kam_u32 sector) {
    switch (kind) {
    case KAM_PACK_ZLIB:
        return kam_unzlib(src, n, dst, cap);
    case KAM_PACK_LZO:
        return kam_unlzo_pieces(src, n, dst, cap, sector);
    case KAM_PACK_ZSTD:
        return kam_unzstd(src, n, dst, cap);
    default:
        return KAM_UNPACK_FAILED;
    }
}

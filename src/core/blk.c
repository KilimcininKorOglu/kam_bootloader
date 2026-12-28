/* KAM block device: byte reads with a cache of 4KB pages. */

#include "kam/blk.h"

#define KAM_BLK_BURST 0x8000u /* sectors in one call: 16MB */

void kam_blk_init(kam_blk_t *b, kam_disk_read_fn read, void *ctx,
                  kam_u64 start, kam_u64 sectors) {
    kam_u32 i;
    b->read = read;
    b->place = 0;
    b->ctx = ctx;
    b->start = start;
    b->bytes = sectors * KAM_SECTOR;
    b->next = 0;
    for (i = 0; i < KAM_BLK_PAGES; i++)
        b->page[i] = 0;
}

/* The cached page with this number, or 0 on a read error. */
static const kam_u8 *kam_blk_page(kam_blk_t *b, kam_u64 number) {
    kam_u64 at = number * KAM_BLK_PAGE;
    kam_u64 n = b->bytes - at;
    kam_u32 i;
    for (i = 0; i < KAM_BLK_PAGES; i++) {
        if (b->page[i] == number + 1)
            return b->data[i];
    }
    i = b->next;
    b->next = (i + 1) % KAM_BLK_PAGES;
    b->page[i] = 0;
    if (n > KAM_BLK_PAGE) /* the last page may be short */
        n = KAM_BLK_PAGE;
    if (b->read(b->ctx, b->start + at / KAM_SECTOR, (kam_u32)(n / KAM_SECTOR),
                b->data[i]))
        return 0;
    b->page[i] = number + 1;
    return b->data[i];
}

/* Whole pages go straight to dst: files are large, the cache is not. */
static int kam_blk_direct(kam_blk_t *b, kam_u64 at, kam_u8 *dst, kam_u64 n) {
    kam_u64 lba = b->start + at / KAM_SECTOR;
    kam_u64 left = n / KAM_SECTOR;
    while (left > 0) {
        kam_u32 now = left > KAM_BLK_BURST ? KAM_BLK_BURST : (kam_u32)left;
        if (b->read(b->ctx, lba, now, dst))
            return 1;
        dst += (kam_u64)now * KAM_SECTOR;
        lba += now;
        left -= now;
    }
    return 0;
}

int kam_blk_read(kam_blk_t *b, kam_u64 at, void *dst, kam_u64 n) {
    kam_u8 *out = (kam_u8 *)dst;
    if (at > b->bytes || n > b->bytes - at)
        return 1;
    while (n > 0) {
        kam_u64 in = at % KAM_BLK_PAGE;
        kam_u64 now = KAM_BLK_PAGE - in;
        if (now > n)
            now = n;
        if (in == 0 && n >= KAM_BLK_PAGE) {
            now = n - n % KAM_BLK_PAGE;
            if (kam_blk_direct(b, at, out, now))
                return 1;
        } else {
            const kam_u8 *page = kam_blk_page(b, at / KAM_BLK_PAGE);
            kam_u64 i;
            if (!page)
                return 1;
            for (i = 0; i < now; i++)
                out[i] = page[in + i];
        }
        out += now;
        at += now;
        n -= now;
    }
    return 0;
}

/* KAM NTFS reader. Every file is a record of attributes. An attribute that is
 * not in the record itself has a list of runs, and a file with many of them
 * has more records, which its attribute list names. Compressed and encrypted
 * files are refused, reparse points (links, deduplicated files) are no files
 * here. */

#include "kam/fs.h"

#define KAM_NT_LIST 0x20u
#define KAM_NT_NAME 0x30u
#define KAM_NT_LABEL 0x60u
#define KAM_NT_DATA 0x80u
#define KAM_NT_ROOT 0x90u /* index: the first entries */
#define KAM_NT_ALLOC 0xA0u /* index: blocks with the others */
#define KAM_NT_BITMAP 0xB0u /* index: which of these are in use */
#define KAM_NT_REPARSE 0xC0u
#define KAM_NT_END 0xFFFFFFFFu

#define KAM_NT_MFT 0u /* numbers of records */
#define KAM_NT_VOLUME 3u
#define KAM_NT_ROOT_DIR 5u
#define KAM_NT_USER 24u /* those before it are of the file system */

#define KAM_NT_REF 0xFFFFFFFFFFFFull /* a record number in a reference */
#define KAM_NT_LIST_MAX (1u << 20)

/* What the buffers of kam_ntfs_t hold. */
#define KAM_NT_BASE 0u /* the first record of a file */
#define KAM_NT_MORE 1u /* another one */
#define KAM_NT_MFT0 2u /* the first record of the MFT, always */
#define KAM_NT_MFT1 3u /* another record of the MFT */

/* kam_node_t.flags */
#define KAM_NT_PACKED 1u /* compressed or encrypted */

/* An attribute inside of a buffer. */
typedef struct kam_nattr {
    const kam_u8 *p;
    kam_u32 len;
} kam_nattr_t;

/* ---------------- attributes of one record ---------------- */

/* Put back the last two bytes of each sector, which the disk has in a list
 * at the start. 0 = the block was not written whole. */
static int kam_nt_fixup(kam_u8 *b, kam_u32 size) {
    kam_u32 at = kam_le16(b + 4), n = kam_le16(b + 6), i;
    if (n != size / KAM_SECTOR + 1 || at + n * 2 > size)
        return 0;
    for (i = 1; i < n; i++) {
        kam_u8 *end = b + i * KAM_SECTOR - 2;
        if (end[0] != b[at] || end[1] != b[at + 1])
            return 0;
        end[0] = b[at + i * 2];
        end[1] = b[at + i * 2 + 1];
    }
    return 1;
}

/* The parts of an index have the name $I30, all others here have none. */
static int kam_nt_name_ok(kam_u32 type, const kam_u8 *name, kam_u32 chars) {
    static const char i30[] = "$I30";
    kam_u32 i;
    if (type != KAM_NT_ROOT && type != KAM_NT_ALLOC && type != KAM_NT_BITMAP)
        return chars == 0;
    for (i = 0; i < 4 && chars == 4; i++) {
        if (kam_le16(name + i * 2) != (kam_u32)i30[i])
            return 0;
    }
    return chars == 4;
}

static int kam_nt_far(const kam_nattr_t *a) {
    return a->p[8] != 0;
}

/* The fixed part, and the name or the value, lie inside of the attribute. */
static int kam_nattr_ok(const kam_nattr_t *a) {
    if (a->len < 24 || kam_le16(a->p + 10) + a->p[9] * 2u > a->len)
        return 0;
    if (kam_nt_far(a))
        return a->len >= 64 && kam_le16(a->p + 32) < a->len;
    return kam_le16(a->p + 20) <= a->len &&
           kam_le32(a->p + 16) <= a->len - kam_le16(a->p + 20);
}

/* a covers the cluster vcn of its stream. */
static int kam_nattr_has(const kam_nattr_t *a, kam_u64 vcn) {
    return !kam_nt_far(a) ||
           (kam_le64(a->p + 16) <= vcn && vcn <= kam_le64(a->p + 24));
}

/* The attribute of a record with the cluster vcn. 0 = it is not there. */
static int kam_nt_pick(const kam_ntfs_t *t, kam_u32 slot, kam_u32 type,
                       kam_u64 vcn, kam_nattr_t *a) {
    const kam_u8 *r = t->buf[slot];
    kam_u32 at = kam_le16(r + 20);
    while (at + 24 <= t->record) {
        kam_u32 kind = kam_le32(r + at);
        a->p = r + at;
        a->len = kam_le32(r + at + 4);
        if (kind == KAM_NT_END || a->len > t->record - at || !kam_nattr_ok(a))
            return 0;
        if (kind == type &&
            kam_nt_name_ok(type, a->p + kam_le16(a->p + 10), a->p[9]) &&
            kam_nattr_has(a, vcn))
            return 1;
        at += a->len;
    }
    return 0;
}

/* ---------------- runs ---------------- */

static kam_u64 kam_nt_number(const kam_u8 *p, kam_u32 n, int sign) {
    kam_u64 v = sign && n && (p[n - 1] & 0x80) ? ~0ull : 0;
    while (n > 0)
        v = v << 8 | p[--n];
    return v;
}

/* The run lies inside of the volume. */
static int kam_nt_run_ok(const kam_ntfs_t *t, const kam_run_t *run, int hole) {
    if (run->count == 0 || run->count > t->clusters)
        return 0;
    return hole || (run->block != 0 && run->block <= t->clusters - run->count);
}

/* The run at *at in the list of a, and *at behind it. *lcn is the place of
 * the last run that is no hole, because the list has only the distance. */
static int kam_nt_run_next(const kam_ntfs_t *t, const kam_nattr_t *a,
                           kam_u32 *at, kam_u64 *lcn, kam_run_t *run) {
    kam_u32 n, m;
    if (*at >= a->len)
        return 0;
    n = a->p[*at] & 15u; /* bytes of the length and of the distance */
    m = a->p[*at] >> 4;
    if (n == 0 || n > 8 || m > 8 || *at + 1 + n + m > a->len)
        return 0;
    run->count = kam_nt_number(a->p + *at + 1, n, 0);
    *lcn += kam_nt_number(a->p + *at + 1 + n, m, 1);
    run->block = m ? *lcn : 0;
    *at += 1 + n + m;
    return kam_nt_run_ok(t, run, m == 0);
}

/* Where the cluster vcn of a is. block 0 = a hole. */
static kam_fs_status_t kam_nt_run(const kam_ntfs_t *t, const kam_nattr_t *a,
                                  kam_u64 vcn, kam_run_t *run) {
    kam_u32 at = kam_le16(a->p + 32);
    kam_u64 left = vcn - kam_le64(a->p + 16), lcn = 0;
    while (kam_nt_run_next(t, a, &at, &lcn, run)) {
        if (left < run->count) {
            run->block += run->block ? left : 0;
            run->count -= left;
            return KAM_FS_OK;
        }
        left -= run->count;
    }
    return KAM_FS_BROKEN;
}

/* The start of n bytes from at on, as far as they lie in one piece. *n
 * becomes that length. */
static kam_fs_status_t kam_nattr_read(kam_fs_t *fs, const kam_nattr_t *a,
                                      kam_u64 at, kam_u8 *dst, kam_u64 *n) {
    const kam_ntfs_t *t = &fs->u.ntfs;
    kam_run_t run;
    kam_fs_status_t s;
    kam_u64 i;
    if (!kam_nt_far(a)) {
        kam_u32 size = kam_le32(a->p + 16);
        if (at >= size || *n > size - at)
            return KAM_FS_BROKEN;
        for (i = 0; i < *n; i++)
            dst[i] = a->p[kam_le16(a->p + 20) + at + i];
        return KAM_FS_OK;
    }
    s = kam_nt_run(t, a, at / t->cluster, &run);
    if (s != KAM_FS_OK)
        return s;
    i = run.count * t->cluster - at % t->cluster;
    if (*n > i)
        *n = i;
    if (run.block)
        return kam_blk_read(fs->blk, run.block * t->cluster + at % t->cluster,
                            dst, *n)
                   ? KAM_FS_BROKEN
                   : KAM_FS_OK;
    for (i = 0; i < *n; i++)
        dst[i] = 0;
    return KAM_FS_OK;
}

/* ---------------- records ---------------- */

/* The number of bytes in the stream of a, which is its first part. */
static kam_u64 kam_nattr_size(const kam_nattr_t *a) {
    return kam_nt_far(a) ? kam_le64(a->p + 48) : kam_le32(a->p + 16);
}

/* The entry of the attribute list a at at: 40 bytes, zeros behind the end. The
 * name of an index fits. */
static kam_fs_status_t kam_nt_list_entry(kam_fs_t *fs, const kam_nattr_t *a,
                                         kam_u64 at, kam_u64 size,
                                         kam_u8 *e) {
    kam_u64 want = size - at < 40 ? size - at : 40, i, n;
    for (i = 0; i < want; i += n) {
        kam_fs_status_t s;
        n = want - i;
        s = kam_nattr_read(fs, a, at + i, e + i, &n);
        if (s != KAM_FS_OK)
            return s;
    }
    for (; i < 40; i++)
        e[i] = 0;
    return kam_le16(e + 4) >= 26 ? KAM_FS_OK : KAM_FS_BROKEN;
}

/* Look into the attribute list a for the record with the cluster vcn of an
 * attribute. */
static kam_fs_status_t kam_nt_listed(kam_fs_t *fs, const kam_nattr_t *a,
                                     kam_u32 type, kam_u64 vcn, kam_u64 *id) {
    kam_u64 size = kam_nattr_size(a), at;
    kam_fs_status_t found = KAM_FS_MISSING;
    kam_u8 e[40];
    if (size > KAM_NT_LIST_MAX)
        return KAM_FS_BROKEN;
    for (at = 0; at + 26 <= size; at += kam_le16(e + 4)) {
        kam_fs_status_t s = kam_nt_list_entry(fs, a, at, size, e);
        if (s != KAM_FS_OK)
            return s;
        if (kam_le32(e) == type && kam_le64(e + 8) <= vcn && e[7] <= 32 &&
            kam_nt_name_ok(type, e + e[7], e[6])) {
            *id = kam_le64(e + 16) & KAM_NT_REF;
            found = KAM_FS_OK;
        }
    }
    return found;
}

static kam_fs_status_t kam_nt_load(kam_fs_t *fs, kam_u32 slot, kam_u64 id);

/* The part of the MFT with the cluster vcn. whole = 0: only the first record
 * of the MFT may be used, which has to know where its others are. */
static kam_fs_status_t kam_nt_mft(kam_fs_t *fs, kam_u64 vcn, int whole,
                                  kam_nattr_t *a) {
    const kam_ntfs_t *t = &fs->u.ntfs;
    kam_fs_status_t s;
    kam_u64 id = 0;
    if (kam_nt_pick(t, KAM_NT_MFT0, KAM_NT_DATA, vcn, a))
        return KAM_FS_OK;
    if (!whole || !kam_nt_pick(t, KAM_NT_MFT0, KAM_NT_LIST, 0, a))
        return KAM_FS_BROKEN;
    s = kam_nt_listed(fs, a, KAM_NT_DATA, vcn, &id);
    if (s == KAM_FS_OK)
        s = kam_nt_load(fs, KAM_NT_MFT1, id);
    if (s != KAM_FS_OK)
        return KAM_FS_BROKEN;
    return kam_nt_pick(t, KAM_NT_MFT1, KAM_NT_DATA, vcn, a) ? KAM_FS_OK
                                                            : KAM_FS_BROKEN;
}

static int kam_nt_record_ok(const kam_ntfs_t *t, kam_u8 *r) {
    return kam_le32(r) == 0x454C4946u /* FILE */ &&
           kam_nt_fixup(r, t->record) && (kam_le16(r + 22) & 1u);
}

/* Read the record id into a buffer. */
static kam_fs_status_t kam_nt_load(kam_fs_t *fs, kam_u32 slot, kam_u64 id) {
    kam_ntfs_t *t = &fs->u.ntfs;
    kam_u64 at = id * t->record, i, n;
    if (t->held[slot] == id + 1)
        return KAM_FS_OK;
    t->held[slot] = 0;
    for (i = 0; i < t->record; i += n) {
        kam_nattr_t a;
        kam_fs_status_t s = kam_nt_mft(fs, (at + i) / t->cluster,
                                       slot != KAM_NT_MFT1, &a);
        n = t->record - i;
        if (s == KAM_FS_OK)
            s = kam_nt_far(&a)
                    ? kam_nattr_read(fs, &a, at + i, t->buf[slot] + i, &n)
                    : KAM_FS_BROKEN;
        if (s != KAM_FS_OK)
            return s;
    }
    if (!kam_nt_record_ok(t, t->buf[slot]))
        return KAM_FS_BROKEN;
    t->held[slot] = id + 1;
    return KAM_FS_OK;
}

/* The attribute of the file id with the cluster vcn. */
static kam_fs_status_t kam_nt_find(kam_fs_t *fs, kam_u64 id, kam_u32 type,
                                   kam_u64 vcn, kam_nattr_t *a) {
    const kam_ntfs_t *t = &fs->u.ntfs;
    kam_u64 other = 0;
    kam_fs_status_t s = kam_nt_load(fs, KAM_NT_BASE, id);
    if (s != KAM_FS_OK)
        return s;
    if (kam_nt_pick(t, KAM_NT_BASE, type, vcn, a))
        return KAM_FS_OK;
    if (!kam_nt_pick(t, KAM_NT_BASE, KAM_NT_LIST, 0, a))
        return KAM_FS_MISSING;
    s = kam_nt_listed(fs, a, type, vcn, &other);
    if (s == KAM_FS_OK)
        s = kam_nt_load(fs, KAM_NT_MORE, other);
    if (s != KAM_FS_OK)
        return s;
    return kam_nt_pick(t, KAM_NT_MORE, type, vcn, a) ? KAM_FS_OK
                                                     : KAM_FS_BROKEN;
}

/* n bytes of an attribute from at on. */
static kam_fs_status_t kam_nt_stream(kam_fs_t *fs, kam_u64 id, kam_u32 type,
                                     kam_u64 at, kam_u8 *dst, kam_u64 n) {
    while (n > 0) {
        kam_nattr_t a;
        kam_u64 now = n;
        kam_fs_status_t s =
            kam_nt_find(fs, id, type, at / fs->u.ntfs.cluster, &a);
        if (s == KAM_FS_OK)
            s = kam_nattr_read(fs, &a, at, dst, &now);
        if (s != KAM_FS_OK)
            return s == KAM_FS_MISSING ? KAM_FS_BROKEN : s;
        dst += now;
        at += now;
        n -= now;
    }
    return KAM_FS_OK;
}

/* ---------------- directories ---------------- */

/* Entries of an index: len bytes at p, the first one at at. */
typedef struct kam_nindex {
    const kam_u8 *p;
    kam_u32 at;
    kam_u32 len;
} kam_nindex_t;

/* The header of the entries is at the place head of the len bytes at p. */
static kam_fs_status_t kam_nt_entries(const kam_u8 *p, kam_u32 head,
                                      kam_u32 len, kam_nindex_t *x) {
    if (len < head + 16 || kam_le32(p + head) > len - head ||
        kam_le32(p + head + 4) > len - head)
        return KAM_FS_BROKEN;
    x->p = p;
    x->at = head + kam_le32(p + head);
    x->len = head + kam_le32(p + head + 4);
    return KAM_FS_OK;
}

/* 1 = the index block number n is in use. */
static kam_fs_status_t kam_nt_used(kam_fs_t *fs, kam_u64 id, kam_u64 n,
                                   int *used) {
    kam_u8 b = 0;
    kam_fs_status_t s = kam_nt_stream(fs, id, KAM_NT_BITMAP, n / 8, &b, 1);
    *used = b >> (n % 8) & 1;
    return s;
}

/* The entries in the index block number n. */
static kam_fs_status_t kam_nt_block(kam_fs_t *fs, kam_u64 id, kam_u64 n,
                                    kam_nindex_t *x) {
    kam_ntfs_t *t = &fs->u.ntfs;
    int used = 0;
    kam_fs_status_t s = kam_nt_used(fs, id, n, &used);
    if (s != KAM_FS_OK || !used)
        return s;
    s = kam_nt_stream(fs, id, KAM_NT_ALLOC, n * t->index, t->block, t->index);
    if (s != KAM_FS_OK)
        return s;
    if (kam_le32(t->block) != 0x58444E49u /* INDX */ ||
        !kam_nt_fixup(t->block, t->index))
        return KAM_FS_BROKEN;
    return kam_nt_entries(t->block, 24, t->index, x);
}

/* Part 0 of a directory is in its record, the others are index blocks.
 * MISSING = there is no such part, x->len 0 = nothing is in it. */
static kam_fs_status_t kam_nt_part(kam_fs_t *fs, kam_u64 id, kam_u64 part,
                                   kam_nindex_t *x) {
    kam_nattr_t a;
    kam_fs_status_t s;
    x->at = x->len = 0;
    if (part > 0) {
        s = kam_nt_find(fs, id, KAM_NT_ALLOC, 0, &a);
        if (s != KAM_FS_OK)
            return s;
        return part > kam_nattr_size(&a) / fs->u.ntfs.index
                   ? KAM_FS_MISSING
                   : kam_nt_block(fs, id, part - 1, x);
    }
    s = kam_nt_find(fs, id, KAM_NT_ROOT, 0, &a);
    if (s != KAM_FS_OK || kam_nt_far(&a))
        return KAM_FS_BROKEN;
    return kam_nt_entries(a.p + kam_le16(a.p + 20), 16, kam_le32(a.p + 16),
                          x);
}

/* Take the entry at p with len bytes. 0 = it is not one to show: a second
 * name in the 8.3 form, or a file of the file system. */
static int kam_nt_entry(const kam_u8 *p, kam_u32 len, kam_dirent_t *out) {
    kam_char16 name[256];
    kam_u32 n = p[16 + 64], i;
    out->node.id = kam_le64(p) & KAM_NT_REF;
    if (p[16 + 65] == 2 || out->node.id < KAM_NT_USER || 82 + n * 2 > len)
        return 0;
    for (i = 0; i < n; i++)
        name[i] = (kam_char16)kam_le16(p + 82 + i * 2);
    name[n] = 0;
    out->alt[0] = 0;
    return kam_utf8(out->name, sizeof(out->name), name);
}

/* *pos: the part, and in the low 16 bits the place in it. */
static kam_fs_status_t kam_nt_next(kam_fs_t *fs, const kam_node_t *dir,
                                   kam_u64 *pos, kam_dirent_t *out) {
    for (;;) {
        kam_nindex_t x;
        kam_fs_status_t s = kam_nt_part(fs, dir->id, *pos >> 16, &x);
        kam_u32 at = (kam_u32)*pos & 0xFFFFu, len;
        if (s != KAM_FS_OK)
            return s;
        if (at == 0)
            at = x.at;
        for (; at + 16 <= x.len; at += len) {
            len = kam_le16(x.p + at + 8);
            if (len < 16 || len > x.len - at)
                return KAM_FS_BROKEN;
            if (kam_le16(x.p + at + 12) & 2u) /* the last one has no name */
                break;
            if (len >= 82 && kam_nt_entry(x.p + at, len, out)) {
                *pos = (*pos & ~0xFFFFull) | (at + len);
                return KAM_FS_OK;
            }
        }
        *pos = ((*pos >> 16) + 1) << 16;
    }
}

/* ---------------- files ---------------- */

/* The index has a copy of the size, which other names of the file do not
 * keep up to date: the record counts. */
static kam_fs_status_t kam_nt_stat(kam_fs_t *fs, kam_node_t *node) {
    kam_nattr_t a;
    kam_fs_status_t s = kam_nt_find(fs, node->id, KAM_NT_REPARSE, 0, &a);
    node->type = KAM_NODE_OTHER;
    node->flags = 0;
    node->at = node->size = 0;
    if (s != KAM_FS_MISSING)
        return s;
    node->type = KAM_NODE_DIR;
    if (kam_le16(fs->u.ntfs.buf[KAM_NT_BASE] + 22) & 2u)
        return KAM_FS_OK;
    node->type = KAM_NODE_FILE;
    s = kam_nt_find(fs, node->id, KAM_NT_DATA, 0, &a);
    if (s != KAM_FS_OK)
        return s == KAM_FS_MISSING ? KAM_FS_OK : s;
    node->size = kam_nattr_size(&a);
    node->at = kam_nt_far(&a) ? kam_le64(a.p + 56) : node->size;
    if (kam_le16(a.p + 12) & 0x40FFu)
        node->flags = KAM_NT_PACKED;
    return KAM_FS_OK;
}

/* node->at bytes were written, what follows them reads as zeros. */
static kam_fs_status_t kam_nt_read(kam_fs_t *fs, const kam_node_t *node,
                                   kam_u64 at, kam_u8 *dst, kam_u64 n) {
    kam_u64 i = 0;
    if (node->flags & KAM_NT_PACKED)
        return KAM_FS_UNSUPPORTED;
    if (at < node->at) {
        kam_fs_status_t s;
        i = node->at - at < n ? node->at - at : n;
        s = kam_nt_stream(fs, node->id, KAM_NT_DATA, at, dst, i);
        if (s != KAM_FS_OK)
            return s;
    }
    for (; i < n; i++)
        dst[i] = 0;
    return KAM_FS_OK;
}

static kam_fs_status_t kam_nt_where(kam_fs_t *fs, const kam_node_t *node,
                                    kam_u64 at, kam_u64 *byte) {
    (void)fs;
    (void)node;
    (void)at;
    (void)byte;
    return KAM_FS_UNSUPPORTED;
}

/* ---------------- volume ---------------- */

/* A size in clusters, or as a power of two in bytes. */
static kam_u32 kam_nt_bytes(kam_u8 v, kam_u32 cluster) {
    if (v < 0x80)
        return v * cluster;
    return 256u - v < 32 ? 1u << (256u - v) : 0;
}

static int kam_nt_size_ok(kam_u32 v) {
    return v >= KAM_SECTOR && v <= KAM_NT_BLOCK && (v & (v - 1)) == 0;
}

/* Sectors of a cluster: more than 128 are a power of two. */
static kam_u32 kam_nt_per(kam_u8 v) {
    if (v > 0x80)
        return 256u - v < 16 ? 1u << (256u - v) : 0;
    return v & (v - 1) ? 0 : v;
}

static kam_fs_status_t kam_nt_layout(kam_ntfs_t *t, const kam_u8 *b) {
    kam_u32 sector = kam_le16(b + 11), per = kam_nt_per(b[13]);
    if (!kam_nt_size_ok(sector) || per == 0)
        return KAM_FS_BROKEN;
    t->cluster = sector * per;
    t->clusters = kam_le64(b + 40) / per;
    t->record = kam_nt_bytes(b[64], t->cluster);
    t->index = kam_nt_bytes(b[68], t->cluster);
    if (t->clusters == 0 || t->clusters > ~0ull / t->cluster ||
        kam_le64(b + 48) >= t->clusters)
        return KAM_FS_BROKEN;
    return t->cluster <= (2u << 20) && kam_nt_size_ok(t->record) &&
                   kam_nt_size_ok(t->index)
               ? KAM_FS_OK
               : KAM_FS_UNSUPPORTED;
}

/* The serial number as Linux shows it, and the label. */
static void kam_nt_names(kam_fs_t *fs, const kam_u8 *b) {
    static const char hex[] = "0123456789ABCDEF";
    kam_char16 name[129];
    kam_nattr_t a;
    kam_u32 i, n;
    for (i = 0; i < 16; i++)
        fs->uuid[i] = hex[kam_le64(b + 72) >> (60 - 4 * i) & 15];
    if (kam_nt_find(fs, KAM_NT_VOLUME, KAM_NT_LABEL, 0, &a) != KAM_FS_OK ||
        kam_nt_far(&a))
        return;
    n = kam_le32(a.p + 16) / 2;
    if (n > 128)
        n = 128;
    for (i = 0; i < n; i++)
        name[i] = (kam_char16)kam_le16(a.p + kam_le16(a.p + 20) + i * 2);
    name[n] = 0;
    if (!kam_utf8(fs->label, sizeof(fs->label), name))
        fs->label[0] = 0;
}

static int kam_nt_magic(const kam_u8 *b) {
    static const char magic[] = "NTFS    ";
    kam_u32 i;
    for (i = 0; i < 8; i++) {
        if (b[3 + i] != (kam_u8)magic[i])
            return 0;
    }
    return 1;
}

kam_fs_status_t kam_ntfs_mount(kam_fs_t *fs) {
    static const kam_fs_ops_t ops = {kam_nt_next, kam_nt_stat, kam_nt_read,
                                     kam_nt_where, 0};
    kam_ntfs_t *t = &fs->u.ntfs;
    kam_u8 b[KAM_SECTOR];
    kam_fs_status_t s;
    if (kam_blk_read(fs->blk, 0, b, sizeof(b)))
        return KAM_FS_BROKEN;
    if (!kam_nt_magic(b))
        return KAM_FS_MISSING;
    s = kam_nt_layout(t, b);
    if (s != KAM_FS_OK)
        return s;
    if (kam_blk_read(fs->blk, kam_le64(b + 48) * t->cluster,
                     t->buf[KAM_NT_MFT0], t->record) ||
        !kam_nt_record_ok(t, t->buf[KAM_NT_MFT0]))
        return KAM_FS_BROKEN;
    t->held[KAM_NT_MFT0] = KAM_NT_MFT + 1;
    kam_nt_names(fs, b);
    fs->ops = &ops;
    fs->type = "ntfs";
    fs->fold = 1;
    fs->root.type = KAM_NODE_DIR;
    fs->root.id = KAM_NT_ROOT_DIR;
    return kam_nt_load(fs, KAM_NT_BASE, KAM_NT_ROOT_DIR);
}

/* KAM UDF reader (ECMA-167, UDF 1.02) for ISO images that keep their files
 * there, such as those of Windows: one volume with one partition and blocks
 * of 2048 bytes. */

#include "kam/udf.h"

#define KAM_UDF_ANCHOR 256u /* sector */
#define KAM_UDF_DESCS 64u   /* volume descriptors that are looked at */

/* Kinds of descriptors. */
#define KAM_UDF_T_ANCHOR 2u
#define KAM_UDF_T_PART 5u
#define KAM_UDF_T_VOLUME 6u
#define KAM_UDF_T_END 8u
#define KAM_UDF_T_SET 256u
#define KAM_UDF_T_NAME 257u
#define KAM_UDF_T_FILE 261u
#define KAM_UDF_T_LONGFILE 266u /* the longer form of the one above */

#define KAM_UDF_LEN 0x3FFFFFFFu /* bytes in an allocation descriptor */

/* The places in a file entry that differ in its two forms. */
typedef struct kam_udf_fe {
    kam_u32 kind; /* of the allocation descriptors: 0 short, 1 long, 3 data */
    kam_u32 step; /* bytes of one of them */
    kam_u32 from, to; /* where they are */
    kam_u32 size;     /* where their length is */
} kam_udf_fe_t;

/* ---------------- descriptors ---------------- */

static int kam_udf_tag(const kam_u8 *b, kam_u32 want) {
    kam_u8 sum = 0;
    kam_u32 i;
    for (i = 0; i < 16; i++)
        sum = (kam_u8)(sum + (i == 4 ? 0 : b[i]));
    return kam_le16(b) == want && b[4] == sum;
}

static kam_fs_status_t kam_udf_sector(kam_fs_t *fs, kam_u64 lba, kam_u8 *b) {
    return kam_blk_read(fs->blk, lba * KAM_UDF_BLOCK, b, KAM_UDF_BLOCK)
               ? KAM_FS_BROKEN
               : KAM_FS_OK;
}

/* Load the descriptor of the file at the sector id. */
static kam_fs_status_t kam_udf_load(kam_fs_t *fs, kam_u64 id) {
    kam_udf_t *u = &fs->u.udf;
    if (u->held == id + 1)
        return KAM_FS_OK;
    u->held = 0;
    if (kam_udf_sector(fs, id, u->entry) != KAM_FS_OK ||
        (!kam_udf_tag(u->entry, KAM_UDF_T_FILE) &&
         !kam_udf_tag(u->entry, KAM_UDF_T_LONGFILE)))
        return KAM_FS_BROKEN;
    u->held = id + 1;
    return KAM_FS_OK;
}

/* Say what the file entry at the sector id has where. */
static kam_fs_status_t kam_udf_entry(kam_fs_t *fs, kam_u64 id,
                                     kam_udf_fe_t *e) {
    const kam_u8 *b = fs->u.udf.entry;
    kam_u32 head;
    if (kam_udf_load(fs, id) != KAM_FS_OK)
        return KAM_FS_BROKEN;
    head = kam_le16(b) == KAM_UDF_T_FILE ? 168 : 208;
    e->kind = b[34] & 7u;
    e->step = e->kind == 0 ? 8 : 16;
    e->size = head + 4;
    e->from = head + 8 + kam_le32(b + head);
    e->to = e->from + kam_le32(b + e->size);
    if (e->from > KAM_UDF_BLOCK || e->to < e->from || e->to > KAM_UDF_BLOCK)
        return KAM_FS_BROKEN;
    return e->kind < 2 || e->kind == 3 ? KAM_FS_OK : KAM_FS_UNSUPPORTED;
}

/* ---------------- files ---------------- */

/* Where the block index of a file is. */
static kam_fs_status_t kam_udf_map(kam_fs_t *fs, const kam_node_t *node,
                                   kam_u64 index, kam_run_t *run) {
    const kam_udf_t *u = &fs->u.udf;
    kam_udf_fe_t e;
    kam_fs_status_t s = kam_udf_entry(fs, node->id, &e);
    if (s != KAM_FS_OK)
        return s;
    for (; e.from + e.step <= e.to; e.from += e.step) {
        kam_u32 raw = kam_le32(u->entry + e.from);
        kam_u32 count = ((raw & KAM_UDF_LEN) + KAM_UDF_BLOCK - 1) /
                        KAM_UDF_BLOCK;
        if (raw >> 30 == 3) /* the list goes on in another block */
            return KAM_FS_UNSUPPORTED;
        if (count == 0)
            break;
        if (index < count) {
            run->block = raw >> 30 ? 0 /* not written */
                                   : (kam_u64)u->part + index +
                                         kam_le32(u->entry + e.from + 4);
            run->count = count - index;
            return KAM_FS_OK;
        }
        index -= count;
    }
    return KAM_FS_BROKEN;
}

static kam_fs_status_t kam_udf_read(kam_fs_t *fs, const kam_node_t *node,
                                    kam_u64 at, kam_u8 *dst, kam_u64 n) {
    kam_udf_fe_t e;
    kam_u64 i;
    kam_fs_status_t s = kam_udf_entry(fs, node->id, &e);
    if (s != KAM_FS_OK)
        return s;
    if (e.kind != 3)
        return kam_fs_read_map(fs, kam_udf_map, KAM_UDF_BLOCK, node, at, dst,
                               n);
    if (at > e.to - e.from || n > e.to - e.from - at)
        return KAM_FS_BROKEN;
    for (i = 0; i < n; i++)
        dst[i] = fs->u.udf.entry[e.from + at + i];
    return KAM_FS_OK;
}

static kam_fs_status_t kam_udf_where(kam_fs_t *fs, const kam_node_t *node,
                                     kam_u64 at, kam_u64 *byte) {
    kam_udf_fe_t e;
    kam_run_t run;
    kam_fs_status_t s = kam_udf_entry(fs, node->id, &e);
    if (s == KAM_FS_OK)
        s = e.kind == 3 ? KAM_FS_UNSUPPORTED
                        : kam_udf_map(fs, node, at / KAM_UDF_BLOCK, &run);
    if (s != KAM_FS_OK)
        return s;
    if (run.block == 0)
        return KAM_FS_UNSUPPORTED;
    *byte = run.block * KAM_UDF_BLOCK + at % KAM_UDF_BLOCK;
    return KAM_FS_OK;
}

static kam_fs_status_t kam_udf_stat(kam_fs_t *fs, kam_node_t *node) {
    kam_udf_fe_t e;
    kam_fs_status_t s = kam_udf_entry(fs, node->id, &e);
    kam_u8 type = fs->u.udf.entry[27];
    if (s != KAM_FS_OK)
        return s;
    node->type = type == 4   ? KAM_NODE_DIR
                 : type == 5 ? KAM_NODE_FILE
                             : KAM_NODE_OTHER;
    node->flags = 0;
    node->at = 0;
    node->size = kam_le64(fs->u.udf.entry + 56);
    return KAM_FS_OK;
}

/* ---------------- directories ---------------- */

/* One byte or two for a character, as the first byte says. */
static int kam_udf_name(const kam_u8 *b, kam_u32 n, kam_dirent_t *out) {
    kam_char16 name[256];
    kam_u32 wide = n > 0 && b[0] == 16, i, k = 0;
    if (n < 2 || (b[0] != 8 && b[0] != 16))
        return 0;
    for (i = 1; i + wide < n; i += 1 + wide)
        name[k++] = (kam_char16)(wide ? kam_be16(b + i) : b[i]);
    name[k] = 0;
    out->alt[0] = 0;
    return kam_utf8(out->name, sizeof(out->name), name);
}

static kam_fs_status_t kam_udf_next(kam_fs_t *fs, const kam_node_t *dir,
                                    kam_u64 *pos, kam_dirent_t *out) {
    for (;;) {
        kam_u8 b[256];
        kam_u64 at = *pos, name;
        kam_u32 n;
        kam_fs_status_t s;
        if (at >= dir->size || dir->size - at < 40)
            return KAM_FS_MISSING;
        s = kam_udf_read(fs, dir, at, b, 38);
        if (s != KAM_FS_OK)
            return s;
        n = b[19];
        name = at + 38 + kam_le16(b + 36);
        if (!kam_udf_tag(b, KAM_UDF_T_NAME) || name + n > dir->size)
            return KAM_FS_BROKEN;
        *pos = (name + n + 3) & ~3ull;
        out->node.id = (kam_u64)fs->u.udf.part + kam_le32(b + 24);
        if (b[18] & 0x0Cu) /* deleted, or the way up */
            continue;
        s = kam_udf_read(fs, dir, name, b, n);
        if (s != KAM_FS_OK)
            return s;
        if (kam_udf_name(b, n, out))
            return KAM_FS_OK;
    }
}

/* ---------------- volume ---------------- */

/* The volume: blocks of 2048 bytes and one plain partition. */
static int kam_udf_volume_ok(const kam_u8 *b) {
    return kam_le32(b + 212) == KAM_UDF_BLOCK && kam_le32(b + 268) == 1 &&
           b[440] == 1 && b[441] == 6;
}

/* Read the volume descriptors. *set becomes the block with the file set. */
static kam_fs_status_t kam_udf_describe(kam_fs_t *fs, kam_u8 *b,
                                        kam_u32 *set) {
    kam_u32 at = kam_le32(b + 20), n = kam_le32(b + 16) / KAM_UDF_BLOCK, i;
    int part = 0, volume = 0;
    for (i = 0; i < n && i < KAM_UDF_DESCS; i++) {
        if (kam_udf_sector(fs, (kam_u64)at + i, b) != KAM_FS_OK)
            return KAM_FS_BROKEN;
        if (kam_udf_tag(b, KAM_UDF_T_END))
            break;
        if (kam_udf_tag(b, KAM_UDF_T_PART)) {
            fs->u.udf.part = kam_le32(b + 188);
            part = 1;
        } else if (kam_udf_tag(b, KAM_UDF_T_VOLUME)) {
            if (!kam_udf_volume_ok(b))
                return KAM_FS_UNSUPPORTED;
            *set = kam_le32(b + 252);
            volume = 1;
        }
    }
    return part && volume ? KAM_FS_OK : KAM_FS_BROKEN;
}

kam_fs_status_t kam_udf_mount(kam_fs_t *fs, kam_blk_t *b) {
    static const kam_fs_ops_t ops = {kam_udf_next, kam_udf_stat, kam_udf_read,
                                     kam_udf_where, 0};
    kam_u8 *buf = fs->u.udf.entry;
    kam_u32 set = 0;
    kam_usize i;
    kam_fs_status_t s;
    for (i = 0; i < sizeof(*fs); i++)
        ((kam_u8 *)fs)[i] = 0;
    fs->blk = b;
    if (kam_udf_sector(fs, KAM_UDF_ANCHOR, buf) != KAM_FS_OK ||
        !kam_udf_tag(buf, KAM_UDF_T_ANCHOR))
        return KAM_FS_MISSING;
    s = kam_udf_describe(fs, buf, &set);
    if (s != KAM_FS_OK)
        return s;
    if (kam_udf_sector(fs, (kam_u64)fs->u.udf.part + set, buf) != KAM_FS_OK ||
        !kam_udf_tag(buf, KAM_UDF_T_SET))
        return KAM_FS_BROKEN;
    fs->ops = &ops;
    fs->type = "udf";
    fs->fold = 1;
    fs->root.id = (kam_u64)fs->u.udf.part + kam_le32(buf + 404);
    s = kam_udf_stat(fs, &fs->root);
    if (s != KAM_FS_OK)
        return s;
    return fs->root.type == KAM_NODE_DIR ? KAM_FS_OK : KAM_FS_BROKEN;
}

/* ---------------- a longer file ---------------- */

static void kam_udf_put(kam_u8 *p, kam_u64 v, kam_u32 n) {
    for (; n > 0; n--, v >>= 8)
        *p++ = (kam_u8)v;
}

/* CRC-16 with the polynomial 0x1021, from 0. */
static kam_u32 kam_udf_crc(const kam_u8 *p, kam_u32 n) {
    kam_u32 crc = 0, k;
    for (; n > 0; n--) {
        crc ^= (kam_u32)*p++ << 8;
        for (k = 0; k < 8; k++)
            crc = (crc << 1 ^ (crc & 0x8000u ? 0x1021u : 0)) & 0xFFFFu;
    }
    return crc;
}

/* The checksums of the descriptor b with n bytes. */
static void kam_udf_seal(kam_u8 *b, kam_u32 n) {
    kam_u8 sum = 0;
    kam_u32 i;
    kam_udf_put(b + 8, kam_udf_crc(b + 16, n - 16), 2);
    kam_udf_put(b + 10, n - 16, 2);
    b[4] = 0;
    for (i = 0; i < 16; i++)
        sum = (kam_u8)(sum + b[i]);
    b[4] = sum;
}

/* The end of the last descriptor in use. */
static kam_u32 kam_udf_last(const kam_u8 *b, const kam_udf_fe_t *e) {
    kam_u32 at = e->from;
    while (at + e->step <= e->to && (kam_le32(b + at) & KAM_UDF_LEN))
        at += e->step;
    return at;
}

kam_fs_status_t kam_udf_grow(kam_fs_t *fs, const kam_node_t *file, kam_u64 lba,
                             kam_u64 bytes, kam_u8 *b) {
    kam_udf_fe_t e;
    kam_u64 size = (file->size + KAM_UDF_BLOCK - 1) & ~(kam_u64)2047;
    kam_u32 i, at;
    int longer;
    kam_fs_status_t s = kam_udf_entry(fs, file->id, &e);
    if (s != KAM_FS_OK || e.kind == 3)
        return KAM_FS_UNSUPPORTED;
    for (i = 0; i < KAM_UDF_BLOCK; i++)
        b[i] = fs->u.udf.entry[i];
    at = kam_udf_last(b, &e);
    if (at == e.from || at + e.step > KAM_UDF_BLOCK || bytes > KAM_UDF_LEN)
        return KAM_FS_UNSUPPORTED;
    /* Only the last piece may end inside of a block. */
    kam_udf_put(b + at - e.step,
                (kam_le32(b + at - e.step) + KAM_UDF_BLOCK - 1) & ~2047u, 4);
    for (i = 0; i < e.step; i++)
        b[at + i] = 0;
    kam_udf_put(b + at, bytes, 4);
    kam_udf_put(b + at + 4, lba - fs->u.udf.part, 4);
    kam_udf_put(b + e.size, at + e.step - e.from, 4);
    kam_udf_put(b + 56, size + bytes, 8);
    longer = kam_le16(b) == KAM_UDF_T_LONGFILE;
    if (longer)
        kam_udf_put(b + 64, size + bytes, 8);
    kam_udf_put(b + (longer ? 72 : 64),
                (size + bytes + KAM_UDF_BLOCK - 1) / KAM_UDF_BLOCK, 8);
    kam_udf_seal(b, at + e.step);
    return KAM_FS_OK;
}

int kam_udf_windows(kam_blk_t *b) {
    static const kam_char16 path[] = {'\\', 's', 'o', 'u', 'r', 'c', 'e',
                                      's',  '\\', 'b', 'o', 'o', 't', '.',
                                      'w',  'i', 'm', 0};
    static kam_fs_t fs;
    kam_node_t n;
    return kam_udf_mount(&fs, b) == KAM_FS_OK &&
           kam_fs_find(&fs, path, &n) == KAM_FS_OK;
}

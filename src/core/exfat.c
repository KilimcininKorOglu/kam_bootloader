/* KAM exFAT reader, written from the exFAT specification of Microsoft. */

#include "kam/fs.h"

#define KAM_EX_RECORD 32u
#define KAM_EX_NAMES 17u /* records with 15 characters each */

/* Types of directory records. */
#define KAM_EX_LABEL 0x83u
#define KAM_EX_FILE 0x85u
#define KAM_EX_STREAM 0xC0u
#define KAM_EX_NAME 0xC1u

/* kam_node_t.flags */
#define KAM_EX_ROW 1u  /* the clusters are in a row, the FAT has no chain */
#define KAM_EX_OPEN 2u /* the root directory: only the chain has its end */

/* ---------------- clusters ---------------- */

static int kam_ex_cluster_ok(const kam_exfat_t *x, kam_u32 c) {
    return c >= 2 && c - 2 < x->clusters;
}

/* Next cluster of a chain. MISSING = the chain ends after c. */
static kam_fs_status_t kam_ex_step(kam_fs_t *fs, kam_u32 *c) {
    kam_u8 raw[4];
    if (kam_blk_read(fs->blk, fs->u.exfat.table + (kam_u64)*c * 4, raw, 4))
        return KAM_FS_BROKEN;
    *c = kam_le32(raw);
    if (*c == 0xFFFFFFFFu)
        return KAM_FS_MISSING;
    return kam_ex_cluster_ok(&fs->u.exfat, *c) ? KAM_FS_OK : KAM_FS_BROKEN;
}

/* The cluster number index of the chain that starts at first. */
static kam_fs_status_t kam_ex_seek(kam_fs_t *fs, kam_u32 first, kam_u32 index,
                                   kam_u32 *out) {
    kam_exfat_t *x = &fs->u.exfat;
    kam_u32 i = 0;
    *out = first;
    if (x->seen_first == first && x->seen_index <= index) {
        *out = x->seen_cluster;
        i = x->seen_index;
    }
    for (; i < index; i++) {
        kam_fs_status_t s = kam_ex_step(fs, out);
        if (s != KAM_FS_OK)
            return s;
    }
    x->seen_first = first;
    x->seen_index = index;
    x->seen_cluster = *out;
    return KAM_FS_OK;
}

/* The cluster number index of a file, and how many follow it in a row. */
static kam_fs_status_t kam_ex_map(kam_fs_t *fs, const kam_node_t *node,
                                  kam_u64 index, kam_run_t *run) {
    const kam_exfat_t *x = &fs->u.exfat;
    kam_u32 first = (kam_u32)node->id, c = first;
    kam_fs_status_t s;
    if (!kam_ex_cluster_ok(x, first) || index >= x->clusters)
        return KAM_FS_BROKEN; /* longer than the volume: a circle */
    if (node->flags & KAM_EX_ROW) {
        if (index >= x->clusters - (first - 2))
            return KAM_FS_BROKEN;
        run->block = first + index;
        run->count = x->clusters - (first - 2) - index;
        return KAM_FS_OK;
    }
    s = kam_ex_seek(fs, first, (kam_u32)index, &c);
    if (s != KAM_FS_OK)
        return s;
    run->block = c;
    run->count = 1;
    for (; run->count < 4096; run->count++) {
        kam_u32 follow = c;
        if (kam_ex_step(fs, &follow) != KAM_FS_OK || follow != c + 1)
            break;
        c = follow;
    }
    return KAM_FS_OK;
}

/* n bytes from at, in the clusters of the heap. */
static kam_fs_status_t kam_ex_bytes(kam_fs_t *fs, const kam_node_t *node,
                                    kam_u64 at, kam_u8 *dst, kam_u64 n) {
    const kam_exfat_t *x = &fs->u.exfat;
    while (n > 0) {
        kam_u64 in = at % x->cluster, now;
        kam_run_t run;
        kam_fs_status_t s = kam_ex_map(fs, node, at / x->cluster, &run);
        if (s != KAM_FS_OK)
            return s;
        now = run.count * x->cluster - in;
        if (now > n)
            now = n;
        if (kam_blk_read(fs->blk, x->heap + (run.block - 2) * x->cluster + in,
                         dst, now))
            return KAM_FS_BROKEN;
        dst += now;
        at += now;
        n -= now;
    }
    return KAM_FS_OK;
}

/* ---------------- directories ---------------- */

static kam_fs_status_t kam_ex_record(kam_fs_t *fs, const kam_node_t *dir,
                                     kam_u64 pos, kam_u8 *rec) {
    if (!(dir->flags & KAM_EX_OPEN) &&
        (dir->size < KAM_EX_RECORD || pos > dir->size - KAM_EX_RECORD))
        return KAM_FS_MISSING;
    return kam_ex_bytes(fs, dir, pos, rec, KAM_EX_RECORD);
}

static void kam_ex_stream(kam_node_t *n, const kam_u8 *rec) {
    n->flags = rec[1] & 2u ? KAM_EX_ROW : 0;
    n->id = kam_le32(rec + 20);
    n->at = kam_le64(rec + 8);
    n->size = kam_le64(rec + 24);
}

/* The name in the records from pos on. */
static kam_fs_status_t kam_ex_name(kam_fs_t *fs, const kam_node_t *dir,
                                   kam_u64 pos, kam_u32 chars,
                                   kam_dirent_t *out) {
    kam_char16 name[KAM_EX_NAMES * 15 + 1];
    kam_u8 rec[KAM_EX_RECORD];
    kam_u32 i, k;
    for (i = 0; i * 15 < chars; i++) {
        if (kam_ex_record(fs, dir, pos + i * KAM_EX_RECORD, rec) !=
                KAM_FS_OK ||
            rec[0] != KAM_EX_NAME)
            return KAM_FS_BROKEN;
        for (k = 0; k < 15; k++)
            name[i * 15 + k] = (kam_char16)kam_le16(rec + 2 + k * 2);
    }
    name[chars] = 0;
    out->alt[0] = 0;
    return kam_utf8(out->name, sizeof(out->name), name) ? KAM_FS_OK
                                                        : KAM_FS_BROKEN;
}

/* The records behind a file record, more of them: one with the place of the
 * data, then the name. */
static kam_fs_status_t kam_ex_set(kam_fs_t *fs, const kam_node_t *dir,
                                  kam_u64 pos, kam_u32 more,
                                  kam_dirent_t *out) {
    kam_u8 rec[KAM_EX_RECORD];
    if (kam_ex_record(fs, dir, pos, rec) != KAM_FS_OK ||
        rec[0] != KAM_EX_STREAM || rec[3] == 0 || (rec[3] + 14u) / 15 >= more)
        return KAM_FS_BROKEN;
    kam_ex_stream(&out->node, rec);
    return kam_ex_name(fs, dir, pos + KAM_EX_RECORD, rec[3], out);
}

static kam_fs_status_t kam_ex_next(kam_fs_t *fs, const kam_node_t *dir,
                                   kam_u64 *pos, kam_dirent_t *out) {
    kam_u8 rec[KAM_EX_RECORD];
    kam_fs_status_t s;
    for (;;) {
        s = kam_ex_record(fs, dir, *pos, rec);
        if (s != KAM_FS_OK)
            return s;
        if (rec[0] == 0) /* nothing behind this record is in use */
            return KAM_FS_MISSING;
        *pos += KAM_EX_RECORD;
        if (rec[0] == KAM_EX_FILE)
            break;
    }
    s = kam_ex_set(fs, dir, *pos, rec[1], out);
    *pos += (kam_u64)rec[1] * KAM_EX_RECORD;
    out->node.type = kam_le16(rec + 4) & 0x10u ? KAM_NODE_DIR : KAM_NODE_FILE;
    return s;
}

/* The records held everything already. */
static kam_fs_status_t kam_ex_stat(kam_fs_t *fs, kam_node_t *node) {
    (void)fs;
    (void)node;
    return KAM_FS_OK;
}

/* node->at bytes were written, what follows them reads as zeros. */
static kam_fs_status_t kam_ex_read(kam_fs_t *fs, const kam_node_t *node,
                                   kam_u64 at, kam_u8 *dst, kam_u64 n) {
    kam_u64 i = 0;
    if (at < node->at) {
        kam_fs_status_t s;
        i = node->at - at < n ? node->at - at : n;
        s = kam_ex_bytes(fs, node, at, dst, i);
        if (s != KAM_FS_OK)
            return KAM_FS_BROKEN; /* the chain is shorter than the file */
    }
    for (; i < n; i++)
        dst[i] = 0;
    return KAM_FS_OK;
}

static kam_fs_status_t kam_ex_where(kam_fs_t *fs, const kam_node_t *node,
                                    kam_u64 at, kam_u64 *byte) {
    const kam_exfat_t *x = &fs->u.exfat;
    kam_run_t run;
    if (node->at < KAM_SECTOR || at > node->at - KAM_SECTOR)
        return KAM_FS_UNSUPPORTED; /* it would stay unwritten */
    if (kam_ex_map(fs, node, at / x->cluster, &run) != KAM_FS_OK)
        return KAM_FS_BROKEN;
    *byte = x->heap + (run.block - 2) * x->cluster + at % x->cluster;
    return KAM_FS_OK;
}

/* ---------------- volume ---------------- */

static kam_fs_status_t kam_ex_layout(kam_exfat_t *x, const kam_u8 *b) {
    kam_u32 sector = b[108], per = b[109];
    kam_u64 length;
    if (sector < 9 || sector > 12 || per > 25 - sector)
        return KAM_FS_BROKEN;
    x->cluster = 1u << (sector + per);
    x->table = (kam_u64)kam_le32(b + 80) << sector;
    length = (kam_u64)kam_le32(b + 84) << sector;
    if (b[110] == 2 && (b[106] & 1u)) /* the second FAT is the active one */
        x->table += length;
    x->heap = (kam_u64)kam_le32(b + 88) << sector;
    x->clusters = kam_le32(b + 92);
    if (x->clusters == 0 || x->clusters > 0xFFFFFFF5u ||
        ((kam_u64)x->clusters + 2) * 4 > length)
        return KAM_FS_BROKEN;
    return KAM_FS_OK;
}

/* The serial number as Linux shows it, 1234-ABCD. */
static void kam_ex_serial(kam_fs_t *fs, kam_u32 serial) {
    static const char hex[] = "0123456789ABCDEF";
    kam_u32 i, n = 0;
    for (i = 0; i < 8; i++) {
        if (i == 4)
            fs->uuid[n++] = '-';
        fs->uuid[n++] = hex[serial >> (28 - 4 * i) & 15];
    }
}

/* The label is one of the first records of the root directory. */
static void kam_ex_label(kam_fs_t *fs) {
    kam_char16 name[12];
    kam_u8 rec[KAM_EX_RECORD];
    kam_u32 i, n;
    for (i = 0; i < 16; i++) {
        if (kam_ex_record(fs, &fs->root, i * KAM_EX_RECORD, rec) !=
                KAM_FS_OK ||
            rec[0] == 0)
            return;
        if (rec[0] == KAM_EX_LABEL && rec[1] <= 11)
            break;
    }
    if (i == 16)
        return;
    for (n = 0; n < rec[1]; n++)
        name[n] = (kam_char16)kam_le16(rec + 2 + n * 2);
    name[n] = 0;
    if (!kam_utf8(fs->label, sizeof(fs->label), name))
        fs->label[0] = 0;
}

static int kam_ex_magic(const kam_u8 *b) {
    static const char magic[] = "EXFAT   ";
    kam_u32 i;
    for (i = 0; i < 8; i++) {
        if (b[3 + i] != (kam_u8)magic[i])
            return 0;
    }
    return b[510] == 0x55 && b[511] == 0xAA;
}

kam_fs_status_t kam_exfat_mount(kam_fs_t *fs) {
    static const kam_fs_ops_t ops = {kam_ex_next, kam_ex_stat, kam_ex_read,
                                     kam_ex_where, 0};
    kam_u8 b[KAM_SECTOR];
    kam_fs_status_t s;
    if (kam_blk_read(fs->blk, 0, b, sizeof(b)))
        return KAM_FS_BROKEN;
    if (!kam_ex_magic(b))
        return KAM_FS_MISSING;
    s = kam_ex_layout(&fs->u.exfat, b);
    if (s != KAM_FS_OK)
        return s;
    fs->ops = &ops;
    fs->type = "exfat";
    fs->fold = 1;
    fs->root.type = KAM_NODE_DIR;
    fs->root.flags = KAM_EX_OPEN;
    fs->root.id = kam_le32(b + 96);
    if (!kam_ex_cluster_ok(&fs->u.exfat, (kam_u32)fs->root.id))
        return KAM_FS_BROKEN;
    kam_ex_serial(fs, kam_le32(b + 100));
    kam_ex_label(fs);
    return KAM_FS_OK;
}

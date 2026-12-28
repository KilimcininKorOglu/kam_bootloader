/* KAM FAT16 / FAT32 reader, written from the Microsoft FAT specification. */

#include "kam/fs.h"

#define KAM_FAT_RECORD 32u
#define KAM_LFN_CHARS 13u
#define KAM_LFN_RECORDS 20u
#define KAM_ATTR_LFN 0x0Fu
#define KAM_ATTR_LABEL 0x08u
#define KAM_ATTR_DIR 0x10u

/* Long name that the records before a short record spell. */
typedef struct kam_lfn {
    kam_u32 seq; /* number of the last record, 1 = complete, 0 = none */
    kam_u8 sum;  /* checksum of the short name it belongs to */
    kam_char16 name[KAM_LFN_RECORDS * KAM_LFN_CHARS + 1];
} kam_lfn_t;

/* ---------------- volume ---------------- */

static int kam_bpb_ok(const kam_u8 *b) {
    kam_u32 spc = b[13];
    return b[510] == 0x55 && b[511] == 0xAA &&
           kam_le16(b + 11) == KAM_SECTOR && spc != 0 &&
           (spc & (spc - 1)) == 0 && kam_le16(b + 14) != 0 &&
           (b[16] == 1 || b[16] == 2);
}

/* The number of clusters alone tells the FAT type. FAT12 is refused. */
static int kam_fat_layout(kam_fat_t *f, const kam_u8 *b) {
    kam_u64 per_fat = kam_le16(b + 22) ? kam_le16(b + 22) : kam_le32(b + 36);
    kam_u64 total = kam_le16(b + 19) ? kam_le16(b + 19) : kam_le32(b + 32);
    kam_u64 root = kam_le16(b + 14) + b[16] * per_fat;
    kam_u64 data;

    f->root_bytes = kam_le16(b + 17) * KAM_FAT_RECORD;
    data = root + (f->root_bytes + KAM_SECTOR - 1) / KAM_SECTOR;
    if (data >= total)
        return 0;
    f->cluster_bytes = b[13] * KAM_SECTOR;
    f->clusters = (kam_u32)((total - data) / b[13]);
    f->entry_bytes = f->clusters < 65525u ? 2 : 4;
    f->root_cluster = f->entry_bytes == 4 ? kam_le32(b + 44) : 0;
    f->table = (kam_u64)kam_le16(b + 14) * KAM_SECTOR;
    f->root = root * KAM_SECTOR;
    f->data = data * KAM_SECTOR;
    return f->clusters >= 4085u &&
           ((kam_u64)f->clusters + 2) * f->entry_bytes <=
               per_fat * KAM_SECTOR;
}

/* The serial number as Linux shows it, 1234-ABCD, and the label. */
static void kam_fat_names(kam_fs_t *fs, const kam_u8 *b) {
    static const char hex[] = "0123456789ABCDEF";
    const kam_u8 *e = b + (fs->u.fat.entry_bytes == 2 ? 38 : 66);
    kam_u32 serial = kam_le32(e + 1);
    kam_u32 i, n = 0;
    if (e[0] != 0x29) /* no extended boot record */
        return;
    for (i = 0; i < 8; i++) {
        if (i == 4)
            fs->uuid[n++] = '-';
        fs->uuid[n++] = hex[serial >> (28 - 4 * i) & 15];
    }
    kam_fs_label(fs->label, e + 5, 11);
}

static int kam_cluster_ok(const kam_fat_t *f, kam_u32 c) {
    return c >= 2 && c - 2 < f->clusters;
}

static kam_u64 kam_cluster_at(const kam_fat_t *f, kam_u32 c) {
    return f->data + (kam_u64)(c - 2) * f->cluster_bytes;
}

/* Next cluster of a chain. MISSING = the chain ends after c. */
static kam_fs_status_t kam_fat_step(kam_fs_t *fs, kam_u32 *c) {
    const kam_fat_t *f = &fs->u.fat;
    kam_u8 raw[4] = {0, 0, 0, 0};
    kam_u32 v;
    if (kam_blk_read(fs->blk, f->table + (kam_u64)*c * f->entry_bytes, raw,
                     f->entry_bytes))
        return KAM_FS_BROKEN;
    v = kam_le32(raw) & 0x0FFFFFFFu;
    if (v >= (f->entry_bytes == 2 ? 0xFFF8u : 0x0FFFFFF8u))
        return KAM_FS_MISSING;
    *c = v;
    return kam_cluster_ok(f, v) ? KAM_FS_OK : KAM_FS_BROKEN;
}

/* Cluster number index of the chain that starts at first. */
static kam_fs_status_t kam_fat_seek(kam_fs_t *fs, kam_u32 first,
                                    kam_u32 index, kam_u32 *out) {
    kam_fat_t *f = &fs->u.fat;
    kam_u32 c = first, i = 0;
    if (!kam_cluster_ok(f, first) || index >= f->clusters)
        return KAM_FS_BROKEN; /* longer than the volume: a circle */
    if (f->seen_first == first && f->seen_index <= index) {
        c = f->seen_cluster;
        i = f->seen_index;
    }
    for (; i < index; i++) {
        kam_fs_status_t s = kam_fat_step(fs, &c);
        if (s != KAM_FS_OK)
            return s;
    }
    f->seen_first = first;
    f->seen_index = index;
    f->seen_cluster = c;
    *out = c;
    return KAM_FS_OK;
}

/* ---------------- directories ---------------- */

/* Read the record at byte pos of the directory. */
static kam_fs_status_t kam_record(kam_fs_t *fs, const kam_node_t *dir,
                                  kam_u64 pos, kam_u8 *rec) {
    const kam_fat_t *f = &fs->u.fat;
    kam_u32 c = 0;
    kam_u64 at = f->root + pos;
    if (dir->id == 0) { /* the fixed FAT16 root */
        if (pos >= f->root_bytes)
            return KAM_FS_MISSING;
    } else {
        kam_fs_status_t s =
            kam_fat_seek(fs, (kam_u32)dir->id,
                         (kam_u32)(pos / f->cluster_bytes), &c);
        if (s != KAM_FS_OK)
            return s;
        at = kam_cluster_at(f, c) + pos % f->cluster_bytes;
    }
    return kam_blk_read(fs->blk, at, rec, KAM_FAT_RECORD) ? KAM_FS_BROKEN
                                                          : KAM_FS_OK;
}

static kam_u8 kam_short_sum(const kam_u8 *rec) {
    kam_u8 sum = 0;
    int i;
    for (i = 0; i < 11; i++)
        sum = (kam_u8)(((sum & 1) << 7) + (sum >> 1) + rec[i]);
    return sum;
}

/* Take one long-name record. They stand last part first. */
static void kam_lfn_add(kam_lfn_t *l, const kam_u8 *rec) {
    static const kam_u8 at[KAM_LFN_CHARS] = {1,  3,  5,  7,  9,  14, 16,
                                             18, 20, 22, 24, 28, 30};
    kam_u32 n = rec[0] & 0x1Fu;
    kam_u32 i;
    if (rec[0] & 0x40) { /* the end of the name: a new one starts */
        l->seq = n + 1;
        l->sum = rec[13];
        if (n >= 1 && n <= KAM_LFN_RECORDS)
            l->name[n * KAM_LFN_CHARS] = 0;
    }
    if (n < 1 || n > KAM_LFN_RECORDS || l->seq != n + 1 ||
        l->sum != rec[13]) {
        l->seq = 0;
        return;
    }
    for (i = 0; i < KAM_LFN_CHARS; i++)
        l->name[(n - 1) * KAM_LFN_CHARS + i] =
            (kam_char16)kam_le16(rec + at[i]);
    l->seq = n;
}

/* "KERNEL  ELF" -> "KERNEL.ELF". Bytes above 127 depend on a code page
 * that the volume does not name. */
static void kam_short_name(char *out, const kam_u8 *rec) {
    kam_u32 n = 0, i;
    for (i = 0; i < 11; i++) {
        if (i == 8 && rec[8] != ' ')
            out[n++] = '.';
        if (rec[i] != ' ')
            out[n++] = (char)(rec[i] < 128 ? rec[i] : '?');
    }
    out[n] = 0;
}

static void kam_fat_entry(kam_dirent_t *out, const kam_u8 *rec,
                          const kam_lfn_t *l) {
    kam_usize i;
    kam_short_name(out->alt, rec);
    if (l->seq != 1 || l->sum != kam_short_sum(rec) ||
        !kam_utf8(out->name, sizeof(out->name), l->name)) {
        for (i = 0; i < sizeof(out->alt); i++)
            out->name[i] = out->alt[i];
    }
    out->node.type = rec[11] & KAM_ATTR_DIR ? KAM_NODE_DIR : KAM_NODE_FILE;
    out->node.flags = 0;
    out->node.id = (kam_le16(rec + 20) << 16) | kam_le16(rec + 26);
    out->node.at = 0;
    out->node.size = kam_le32(rec + 28);
}

static kam_fs_status_t kam_fat_dir_next(kam_fs_t *fs, const kam_node_t *dir,
                                        kam_u64 *pos, kam_dirent_t *out) {
    kam_lfn_t l;
    l.seq = 0;
    for (;;) {
        kam_u8 rec[KAM_FAT_RECORD];
        kam_fs_status_t s = kam_record(fs, dir, *pos, rec);
        if (s != KAM_FS_OK)
            return s;
        if (rec[0] == 0) /* nothing behind this record is in use */
            return KAM_FS_MISSING;
        *pos += KAM_FAT_RECORD;
        if (rec[0] != 0xE5 && (rec[11] & 0x3F) == KAM_ATTR_LFN) {
            kam_lfn_add(&l, rec);
        } else if (rec[0] == 0xE5 || (rec[11] & KAM_ATTR_LABEL)) {
            l.seq = 0; /* deleted, or the volume label */
        } else {
            kam_fat_entry(out, rec, &l);
            return KAM_FS_OK;
        }
    }
}

/* The record held everything already. ".." of a first-level directory names
 * cluster 0 on FAT32 too. */
static kam_fs_status_t kam_fat_stat(kam_fs_t *fs, kam_node_t *node) {
    if (node->type == KAM_NODE_DIR && node->id == 0)
        *node = fs->root;
    return KAM_FS_OK;
}

/* ---------------- files ---------------- */

/* Clusters in a row are read at once: each BIOS call is slow. */
static kam_fs_status_t kam_fat_read(kam_fs_t *fs, const kam_node_t *node,
                                    kam_u64 at, kam_u8 *dst, kam_u64 n) {
    const kam_fat_t *f = &fs->u.fat;
    while (n > 0) {
        kam_u32 index = (kam_u32)(at / f->cluster_bytes);
        kam_u64 in = at % f->cluster_bytes;
        kam_u64 run = f->cluster_bytes - in;
        kam_u32 first = 0, c = 0, k = 0;
        kam_fs_status_t s =
            kam_fat_seek(fs, (kam_u32)node->id, index, &first);
        while (s == KAM_FS_OK && run < n) {
            s = kam_fat_seek(fs, (kam_u32)node->id, index + ++k, &c);
            if (s != KAM_FS_OK || c != first + k)
                break;
            run += f->cluster_bytes;
        }
        if (s != KAM_FS_OK)
            return KAM_FS_BROKEN; /* the chain is shorter than the file */
        if (run > n)
            run = n;
        if (kam_blk_read(fs->blk, kam_cluster_at(f, first) + in, dst, run))
            return KAM_FS_BROKEN;
        dst += run;
        at += run;
        n -= run;
    }
    return KAM_FS_OK;
}

static kam_fs_status_t kam_fat_where(kam_fs_t *fs, const kam_node_t *node,
                                     kam_u64 at, kam_u64 *byte) {
    const kam_fat_t *f = &fs->u.fat;
    kam_u32 c = 0;
    if (kam_fat_seek(fs, (kam_u32)node->id, (kam_u32)(at / f->cluster_bytes),
                     &c) != KAM_FS_OK)
        return KAM_FS_BROKEN;
    *byte = kam_cluster_at(f, c) + at % f->cluster_bytes;
    return KAM_FS_OK;
}

kam_fs_status_t kam_fat_mount(kam_fs_t *fs) {
    static const kam_fs_ops_t ops = {kam_fat_dir_next, kam_fat_stat,
                                     kam_fat_read, kam_fat_where, 0};
    kam_fat_t *f = &fs->u.fat;
    kam_u8 b[KAM_SECTOR];
    if (kam_blk_read(fs->blk, 0, b, sizeof(b)))
        return KAM_FS_BROKEN;
    if (!kam_bpb_ok(b))
        return KAM_FS_MISSING;
    if (!kam_fat_layout(f, b))
        return KAM_FS_UNSUPPORTED;
    if (f->entry_bytes == 4 && !kam_cluster_ok(f, f->root_cluster))
        return KAM_FS_BROKEN;
    kam_fat_names(fs, b);
    fs->ops = &ops;
    fs->type = "fat";
    fs->fold = 1;
    fs->root.type = KAM_NODE_DIR;
    fs->root.id = f->root_cluster;
    return KAM_FS_OK;
}

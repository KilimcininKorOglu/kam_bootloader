/* KAM FAT reader, written from the Microsoft FAT specification. */

#include "kam/fat.h"
#include "kam/menu.h"

#define KAM_FAT_RECORD 32u
#define KAM_FAT_LFN_CHARS 13u
#define KAM_ATTR_LFN 0x0Fu
#define KAM_ATTR_LABEL 0x08u
#define KAM_ATTR_DIR 0x10u

/* Walk over the sectors of one directory. */
typedef struct kam_fat_walk {
    kam_u32 cluster; /* 0 = the fixed FAT16 root */
    kam_u32 sector;  /* next sector in the cluster or root */
    kam_u32 left;    /* clusters the walk may still enter */
} kam_fat_walk_t;

/* Long name that the records before a short record spell. */
typedef struct kam_fat_lfn {
    kam_u32 seq; /* number of the last record, 1 = complete, 0 = none */
    kam_u8 sum;  /* checksum of the short name it belongs to */
} kam_fat_lfn_t;

static kam_u32 kam_le16(const kam_u8 *p) {
    return (kam_u32)p[0] | ((kam_u32)p[1] << 8);
}

static kam_u32 kam_le32(const kam_u8 *p) {
    return kam_le16(p) | (kam_le16(p + 2) << 16);
}

/* ---------------- volume ---------------- */

static int kam_bpb_ok(const kam_u8 *b) {
    kam_u32 spc = b[13];
    return b[510] == 0x55 && b[511] == 0xAA &&
           kam_le16(b + 11) == KAM_FAT_SECTOR && spc != 0 &&
           (spc & (spc - 1)) == 0 && kam_le16(b + 14) != 0 &&
           (b[16] == 1 || b[16] == 2);
}

/* The number of clusters alone tells the FAT type. FAT12 is refused. */
static int kam_fat_layout(kam_fat_t *f, const kam_u8 *b, kam_u64 lba) {
    kam_u64 per_fat = kam_le16(b + 22) ? kam_le16(b + 22) : kam_le32(b + 36);
    kam_u64 total = kam_le16(b + 19) ? kam_le16(b + 19) : kam_le32(b + 32);
    kam_u64 root = kam_le16(b + 14) + b[16] * per_fat;
    kam_u64 data;

    f->root_sectors = (kam_le16(b + 17) * KAM_FAT_RECORD + 511u) / 512u;
    data = root + f->root_sectors;
    if (data >= total)
        return 0;
    f->cluster_sectors = b[13];
    f->clusters = (kam_u32)((total - data) / f->cluster_sectors);
    f->entry_bytes = f->clusters < 65525u ? 2 : 4;
    f->root_cluster = f->entry_bytes == 4 ? kam_le32(b + 44) : 0;
    f->fat_lba = lba + kam_le16(b + 14);
    f->root_lba = lba + root;
    f->data_lba = lba + data;
    return f->clusters >= 4085u &&
           ((kam_u64)f->clusters + 2) * f->entry_bytes <= per_fat * 512u;
}

static int kam_cluster_ok(const kam_fat_t *f, kam_u32 c) {
    return c >= 2 && c - 2 < f->clusters;
}

kam_fat_status_t kam_fat_mount(kam_fat_t *f, kam_disk_read_fn read, void *ctx,
                               kam_u64 lba) {
    f->read = read;
    f->ctx = ctx;
    f->table_lba = 0; /* never a FAT sector: the boot sector comes first */
    if (read(ctx, lba, 1, f->dir) || !kam_bpb_ok(f->dir) ||
        !kam_fat_layout(f, f->dir, lba))
        return KAM_FAT_BROKEN;
    if (f->entry_bytes == 4 && !kam_cluster_ok(f, f->root_cluster))
        return KAM_FAT_BROKEN;
    return KAM_FAT_OK;
}

/* Next cluster of a chain. Anything that is no data cluster (the end mark
 * too) or a read error gives a number that kam_cluster_ok refuses. */
static kam_u32 kam_fat_next(kam_fat_t *f, kam_u32 c) {
    kam_u32 off = c * f->entry_bytes;
    kam_u64 lba = f->fat_lba + off / KAM_FAT_SECTOR;
    if (lba != f->table_lba) {
        f->table_lba = 0;
        if (f->read(f->ctx, lba, 1, f->table))
            return 0;
        f->table_lba = lba;
    }
    off %= KAM_FAT_SECTOR;
    if (f->entry_bytes == 2)
        return kam_le16(f->table + off);
    return kam_le32(f->table + off) & 0x0FFFFFFFu;
}

static int kam_fat_is_end(const kam_fat_t *f, kam_u32 c) {
    return c >= (f->entry_bytes == 2 ? 0xFFF8u : 0x0FFFFFF8u);
}

static kam_u64 kam_cluster_lba(const kam_fat_t *f, kam_u32 c) {
    return f->data_lba + (kam_u64)(c - 2) * f->cluster_sectors;
}

/* ---------------- directories ---------------- */

static void kam_walk_start(const kam_fat_t *f, kam_fat_walk_t *w,
                           const kam_fat_file_t *dir) {
    w->cluster = dir->cluster ? dir->cluster : f->root_cluster;
    w->sector = 0;
    w->left = f->clusters;
}

/* Load the next sector into f->dir. MISSING = the directory ends. */
static kam_fat_status_t kam_walk_next(kam_fat_t *f, kam_fat_walk_t *w) {
    kam_u64 lba;
    if (w->cluster == 0) {
        if (w->sector >= f->root_sectors)
            return KAM_FAT_MISSING;
        lba = f->root_lba + w->sector++;
        return f->read(f->ctx, lba, 1, f->dir) ? KAM_FAT_BROKEN : KAM_FAT_OK;
    }
    if (w->sector == f->cluster_sectors) {
        w->cluster = kam_fat_next(f, w->cluster);
        w->sector = 0;
        if (kam_fat_is_end(f, w->cluster))
            return KAM_FAT_MISSING;
        if (--w->left == 0) /* the chain runs in a circle */
            return KAM_FAT_BROKEN;
    }
    if (!kam_cluster_ok(f, w->cluster))
        return KAM_FAT_BROKEN;
    lba = kam_cluster_lba(f, w->cluster) + w->sector++;
    return f->read(f->ctx, lba, 1, f->dir) ? KAM_FAT_BROKEN : KAM_FAT_OK;
}

static kam_u8 kam_short_sum(const kam_u8 *rec) {
    kam_u8 sum = 0;
    int i;
    for (i = 0; i < 11; i++)
        sum = (kam_u8)(((sum & 1) << 7) + (sum >> 1) + rec[i]);
    return sum;
}

/* Take one long-name record. They stand last part first. */
static void kam_lfn_add(kam_fat_t *f, kam_fat_lfn_t *l, const kam_u8 *rec) {
    static const kam_u8 at[KAM_FAT_LFN_CHARS] = {1,  3,  5,  7,  9,  14, 16,
                                                 18, 20, 22, 24, 28, 30};
    kam_u32 n = rec[0] & 0x1Fu;
    kam_u32 i;
    if (rec[0] & 0x40) { /* the end of the name: a new one starts */
        l->seq = n + 1;
        l->sum = rec[13];
        if (n >= 1 && n <= 20)
            f->name[n * KAM_FAT_LFN_CHARS] = 0;
    }
    if (n < 1 || n > 20 || l->seq != n + 1 || l->sum != rec[13]) {
        l->seq = 0;
        return;
    }
    for (i = 0; i < KAM_FAT_LFN_CHARS; i++)
        f->name[(n - 1) * KAM_FAT_LFN_CHARS + i] =
            (kam_char16)kam_le16(rec + at[i]);
    l->seq = n;
}

/* One path component, up to '\' or the end, against a full name. */
static int kam_name_eq(const kam_char16 *part, const kam_char16 *name) {
    while (*name && kam_fold(*part) == kam_fold(*name)) {
        part++;
        name++;
    }
    return *name == 0 && (*part == 0 || *part == '\\');
}

static int kam_short_eq(const kam_char16 *part, const kam_u8 *rec) {
    kam_char16 name[13];
    kam_u32 n = 0, i;
    for (i = 0; i < 11; i++) {
        if (i == 8 && rec[8] != ' ')
            name[n++] = '.';
        if (rec[i] != ' ')
            name[n++] = rec[i];
    }
    name[n] = 0;
    return kam_name_eq(part, name);
}

/* Take the next record. 1 = it is a file or directory with the name part. */
static int kam_record_is(kam_fat_t *f, kam_fat_lfn_t *l, const kam_u8 *rec,
                         const kam_char16 *part) {
    int long_ok = l->seq == 1 && l->sum == kam_short_sum(rec);
    if (rec[0] != 0xE5 && (rec[11] & 0x3F) == KAM_ATTR_LFN) {
        kam_lfn_add(f, l, rec);
        return 0;
    }
    l->seq = 0;
    if (rec[0] == 0xE5 || (rec[11] & KAM_ATTR_LABEL)) /* deleted */
        return 0;
    return kam_short_eq(part, rec) || (long_ok && kam_name_eq(part, f->name));
}

/* Look for part in the loaded sector. MISSING = go on with the next one,
 * out->cluster is 1 when the directory ends here. */
static kam_fat_status_t kam_fat_scan(kam_fat_t *f, kam_fat_lfn_t *l,
                                     const kam_char16 *part,
                                     kam_fat_file_t *out) {
    const kam_u8 *rec = f->dir;
    for (; rec < f->dir + KAM_FAT_SECTOR && rec[0]; rec += KAM_FAT_RECORD) {
        if (kam_record_is(f, l, rec, part)) {
            out->cluster = (kam_le16(rec + 20) << 16) | kam_le16(rec + 26);
            out->size = kam_le32(rec + 28);
            out->is_dir = (rec[11] & KAM_ATTR_DIR) != 0;
            return KAM_FAT_OK;
        }
    }
    out->cluster = rec < f->dir + KAM_FAT_SECTOR;
    return KAM_FAT_MISSING;
}

static kam_fat_status_t kam_fat_lookup(kam_fat_t *f, const kam_char16 *part,
                                       kam_fat_file_t *cur) {
    kam_fat_walk_t w;
    kam_fat_lfn_t lfn = {0, 0};
    kam_fat_file_t hit = {0, 0, 0};
    kam_fat_status_t s;
    kam_walk_start(f, &w, cur);
    while ((s = kam_walk_next(f, &w)) == KAM_FAT_OK) {
        s = kam_fat_scan(f, &lfn, part, &hit);
        if (s == KAM_FAT_OK) {
            *cur = hit;
            return s;
        }
        if (hit.cluster)
            break;
    }
    return s;
}

kam_fat_status_t kam_fat_find(kam_fat_t *f, const kam_char16 *path,
                              kam_fat_file_t *out) {
    kam_fat_file_t cur = {0, 0, 1};
    while (*path == '\\')
        path++;
    while (*path) {
        kam_fat_status_t s =
            cur.is_dir ? kam_fat_lookup(f, path, &cur) : KAM_FAT_MISSING;
        if (s != KAM_FAT_OK)
            return s;
        while (*path && *path != '\\')
            path++;
        while (*path == '\\')
            path++;
    }
    if (cur.is_dir)
        return KAM_FAT_MISSING;
    *out = cur;
    return KAM_FAT_OK;
}

/* ---------------- files ---------------- */

/* Clusters in a row are read at once: each BIOS call is slow. */
kam_fat_status_t kam_fat_read(kam_fat_t *f, const kam_fat_file_t *file,
                              kam_u8 *dst) {
    kam_u64 left = ((kam_u64)file->size + 511u) / 512u;
    kam_u32 c = file->cluster;
    while (left > 0) {
        kam_u32 first = c;
        kam_u64 n = 0;
        do {
            if (!kam_cluster_ok(f, c))
                return KAM_FAT_BROKEN;
            n += f->cluster_sectors;
            c = kam_fat_next(f, c);
        } while (n < left && c == first + n / f->cluster_sectors);
        if (n > left)
            n = left;
        if (f->read(f->ctx, kam_cluster_lba(f, first), (kam_u32)n, dst))
            return KAM_FAT_BROKEN;
        dst += n * KAM_FAT_SECTOR;
        left -= n;
    }
    return KAM_FAT_OK;
}

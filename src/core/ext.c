/* KAM ext2 / ext3 / ext4 reader, written from the disk layout in the Linux
 * kernel documentation (Documentation/filesystems/ext4).
 *
 * The journal is not replayed: after a crash, a file that was being written
 * may be old or incomplete. Linux repairs it on its next start. */

#include "kam/fs.h"

#define KAM_EXT_SUPER 1024u
#define KAM_EXT_MAGIC 0xEF53u

#define KAM_COMPAT_SPARSE2 0x200u
#define KAM_RO_SPARSE 0x1u
#define KAM_RO_SHARED 0x4000u /* files may share blocks */

#define KAM_INCOMPAT_FILETYPE 0x2u
#define KAM_INCOMPAT_RECOVER 0x4u /* the journal holds newer blocks */
#define KAM_INCOMPAT_META_BG 0x10u
#define KAM_INCOMPAT_64BIT 0x80u
/* Features that change nothing for a reader, or that this one knows:
 * filetype, recover, meta_bg, extents, 64bit, mmp, flex_bg, ea_inode,
 * csum_seed, largedir, inline_data, encrypt, casefold. The last three are
 * marked at each file that uses them. */
#define KAM_INCOMPAT_KNOWN 0x3E7D6u

#define KAM_EXT_ENCRYPT 0x800u
#define KAM_EXT_EXTENTS 0x80000u
#define KAM_EXT_INLINE 0x10000000u
/* Append only, compressed, immutable, data in the journal, verity. */
#define KAM_EXT_NO_WRITE 0x104034u

#define KAM_EXT_MAP_BYTES 60u /* i_block */
#define KAM_EXT_DIRECT 12u
#define KAM_EXTENT_MAGIC 0xF30Au
#define KAM_EXTENT_DEPTH 5u
#define KAM_EXTENT_BYTES 12u

/* ---------------- volume ---------------- */

static int kam_power_of(kam_u64 v, kam_u64 base) {
    while (v % base == 0)
        v /= base;
    return v == 1;
}

/* A copy of the superblock stands at the start of the group. */
static int kam_has_super(const kam_ext_t *e, kam_u64 group) {
    if (group == 0)
        return 1;
    if (e->compat & KAM_COMPAT_SPARSE2)
        return group == e->backup[0] || group == e->backup[1];
    return !(e->ro_compat & KAM_RO_SPARSE) || group == 1 ||
           kam_power_of(group, 3) || kam_power_of(group, 5) ||
           kam_power_of(group, 7);
}

/* Byte address of a group descriptor. */
static kam_u64 kam_group_at(const kam_ext_t *e, kam_u64 group) {
    kam_u64 per_block = e->block / e->desc_bytes;
    kam_u64 table = group / per_block; /* block of the descriptor table */
    kam_u64 block = e->first + 1 + table;
    if ((e->incompat & KAM_INCOMPAT_META_BG) && table >= e->first_meta_bg) {
        kam_u64 home = table * per_block;
        block = e->first + home * e->per_group + (kam_u64)kam_has_super(e, home);
    }
    return block * e->block + group % per_block * e->desc_bytes;
}

static void kam_ext_super(kam_ext_t *e, const kam_u8 *s) {
    int old = kam_le32(s + 0x4C) == 0; /* revision 0: fixed sizes */
    e->inodes = kam_le32(s);
    e->blocks = kam_le32(s + 0x04);
    e->first = kam_le32(s + 0x14);
    e->per_group = kam_le32(s + 0x20);
    e->inodes_per_group = kam_le32(s + 0x28);
    e->inode_bytes = old ? 128u : kam_le16(s + 0x58);
    e->compat = old ? 0 : kam_le32(s + 0x5C);
    e->incompat = old ? 0 : kam_le32(s + 0x60);
    e->ro_compat = old ? 0 : kam_le32(s + 0x64);
    e->first_meta_bg = kam_le32(s + 0x104);
    e->backup[0] = kam_le32(s + 0x24C);
    e->backup[1] = kam_le32(s + 0x250);
    e->desc_bytes = 32;
    if (e->incompat & KAM_INCOMPAT_64BIT) {
        e->desc_bytes = kam_le16(s + 0xFE);
        e->blocks |= (kam_u64)kam_le32(s + 0x150) << 32;
    }
}

/* A size on the disk: a power of two from lo to hi. */
static int kam_size_ok(kam_u32 v, kam_u32 lo, kam_u32 hi) {
    return v >= lo && v <= hi && (v & (v - 1)) == 0;
}

static int kam_ext_sane(const kam_ext_t *e, kam_u64 bytes) {
    return kam_size_ok(e->inode_bytes, 128, e->block) &&
           kam_size_ok(e->desc_bytes, 32, 1024) && e->per_group != 0 &&
           e->inodes_per_group != 0 && e->first < e->blocks &&
           e->blocks <= bytes / e->block;
}

/* ---------------- inodes ---------------- */

static kam_node_type_t kam_mode_type(kam_u32 mode) {
    switch (mode & 0xF000u) {
    case 0x8000u:
        return KAM_NODE_FILE;
    case 0x4000u:
        return KAM_NODE_DIR;
    case 0xA000u:
        return KAM_NODE_LINK;
    default:
        return KAM_NODE_OTHER;
    }
}

/* Byte address of the inode, or 0. */
static kam_u64 kam_inode_at(kam_fs_t *fs, kam_u64 number) {
    const kam_ext_t *e = &fs->u.ext;
    kam_u64 group = (number - 1) / e->inodes_per_group;
    kam_u64 index = (number - 1) % e->inodes_per_group;
    kam_u8 d[64];
    kam_u64 table;
    if (number == 0 || number > e->inodes)
        return 0;
    if (kam_blk_read(fs->blk, kam_group_at(e, group), d,
                     e->desc_bytes < 64 ? 32 : 64))
        return 0;
    table = kam_le32(d + 0x08);
    if (e->desc_bytes >= 64)
        table |= (kam_u64)kam_le32(d + 0x28) << 32;
    if (table == 0 || table >= e->blocks)
        return 0;
    return table * e->block + index * e->inode_bytes;
}

static kam_fs_status_t kam_ext_stat(kam_fs_t *fs, kam_node_t *node) {
    kam_u64 at = kam_inode_at(fs, node->id);
    kam_u8 i[128];
    if (at == 0 || kam_blk_read(fs->blk, at, i, sizeof(i)))
        return KAM_FS_BROKEN;
    node->type = kam_mode_type(kam_le16(i));
    node->flags = kam_le32(i + 0x20);
    node->at = at + 0x28;
    node->size = kam_le32(i + 0x04);
    if (node->type == KAM_NODE_FILE) /* ext2 keeps an ACL there for others */
        node->size |= (kam_u64)kam_le32(i + 0x6C) << 32;
    return KAM_FS_OK;
}

/* ---------------- block maps ---------------- */

/* Blocks in a row: count of them from the disk block, 0 = a hole. */
typedef struct kam_run {
    kam_u64 block;
    kam_u64 count;
} kam_run_t;

/* Last record of an extent node that starts at or before want. 0 = none. */
static int kam_extent_pick(kam_fs_t *fs, kam_u64 at, kam_u32 entries,
                           kam_u32 want, kam_u8 *rec) {
    kam_u32 lo = 0, hi = entries; /* the first record behind want */
    while (lo < hi) {
        kam_u32 mid = (lo + hi) / 2;
        if (kam_blk_read(fs->blk, at + (kam_u64)mid * KAM_EXTENT_BYTES, rec,
                         4))
            return 0;
        if (kam_le32(rec) <= want)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo > 0 &&
           kam_blk_read(fs->blk, at + (kam_u64)(lo - 1) * KAM_EXTENT_BYTES,
                        rec, KAM_EXTENT_BYTES) == 0;
}

static void kam_extent_run(const kam_u8 *rec, kam_u32 want, kam_run_t *run) {
    kam_u32 count = kam_le16(rec + 4);
    kam_u32 skip = want - kam_le32(rec);
    int empty = count > 32768u; /* allocated, but never written */
    if (empty)
        count -= 32768u;
    run->block = 0;
    run->count = 1;
    if (skip >= count)
        return; /* between two extents */
    run->count = count - skip;
    if (!empty)
        run->block = (kam_le32(rec + 8) | (kam_u64)kam_le16(rec + 6) << 32) +
                     skip;
}

/* Header of a node with room bytes. Returns its entry count, or -1. */
static int kam_extent_head(kam_fs_t *fs, kam_u64 at, kam_u32 room,
                           kam_u32 *depth) {
    kam_u8 h[12];
    kam_u32 entries;
    if (kam_blk_read(fs->blk, at, h, sizeof(h)))
        return -1;
    entries = kam_le16(h + 2);
    *depth = kam_le16(h + 6);
    if (kam_le16(h) != KAM_EXTENT_MAGIC || *depth > KAM_EXTENT_DEPTH ||
        (entries + 1) * KAM_EXTENT_BYTES > room)
        return -1;
    return (int)entries;
}

static kam_fs_status_t kam_map_extent(kam_fs_t *fs, const kam_node_t *node,
                                      kam_u32 want, kam_run_t *run) {
    const kam_ext_t *e = &fs->u.ext;
    kam_u64 at = node->at;
    kam_u32 depth = 0, last = KAM_EXTENT_DEPTH + 1;
    kam_u32 room = KAM_EXT_MAP_BYTES;
    kam_u8 rec[KAM_EXTENT_BYTES];
    run->block = 0;
    run->count = 1;
    for (;;) {
        kam_u64 block;
        int entries = kam_extent_head(fs, at, room, &depth);
        if (entries < 0 || depth >= last) /* each level is one lower */
            return KAM_FS_BROKEN;
        if (entries == 0 ||
            !kam_extent_pick(fs, at + KAM_EXTENT_BYTES, (kam_u32)entries,
                             want, rec))
            return KAM_FS_OK;
        if (depth == 0) {
            kam_extent_run(rec, want, run);
            return KAM_FS_OK;
        }
        block = kam_le32(rec + 4) | (kam_u64)kam_le16(rec + 8) << 32;
        if (block == 0 || block >= e->blocks)
            return KAM_FS_BROKEN;
        at = block * e->block;
        room = e->block;
        last = depth;
    }
}

/* Count the block numbers behind slot that go on in a row: one read of many
 * blocks is much faster than many reads. */
static void kam_table_run(kam_fs_t *fs, kam_u64 at, kam_u32 slot,
                          kam_u32 slots, kam_run_t *run) {
    kam_u8 raw[4];
    while (run->block != 0 && slot + run->count < slots &&
           kam_blk_read(fs->blk, at + (slot + run->count) * 4, raw, 4) == 0 &&
           kam_le32(raw) == run->block + run->count)
        run->count++;
}

/* The classic map: 12 blocks, then one, two and three levels of tables. */
static kam_fs_status_t kam_map_table(kam_fs_t *fs, const kam_node_t *node,
                                     kam_u32 want, kam_run_t *run) {
    const kam_ext_t *e = &fs->u.ext;
    kam_u64 per = e->block / 4;
    kam_u64 left = want, span = 1;
    kam_u64 at = node->at;
    kam_u32 slot = want, level = 0;
    kam_u32 slots = KAM_EXT_DIRECT;
    kam_u8 raw[4];
    if (want >= KAM_EXT_DIRECT) {
        left -= KAM_EXT_DIRECT;
        for (level = 1, span = per; left >= span && level < 4; level++) {
            left -= span;
            span *= per;
        }
        if (level > 3)
            return KAM_FS_BROKEN;
        slot = KAM_EXT_DIRECT + level - 1;
    }
    run->count = 1;
    for (;;) {
        if (kam_blk_read(fs->blk, at + (kam_u64)slot * 4, raw, 4))
            return KAM_FS_BROKEN;
        run->block = kam_le32(raw);
        if (level-- == 0 || run->block == 0) {
            kam_table_run(fs, at, slot, slots, run);
            return KAM_FS_OK;
        }
        if (run->block >= e->blocks)
            return KAM_FS_BROKEN;
        at = run->block * e->block;
        slots = e->block / 4;
        span /= per;
        slot = (kam_u32)(left / span);
        left %= span;
    }
}

static kam_fs_status_t kam_ext_map(kam_fs_t *fs, const kam_node_t *node,
                                   kam_u64 index, kam_run_t *run) {
    const kam_ext_t *e = &fs->u.ext;
    kam_fs_status_t s;
    if (node->flags & (KAM_EXT_ENCRYPT | KAM_EXT_INLINE))
        return KAM_FS_UNSUPPORTED;
    if (index > 0xFFFFFFFFu)
        return KAM_FS_BROKEN;
    s = node->flags & KAM_EXT_EXTENTS
            ? kam_map_extent(fs, node, (kam_u32)index, run)
            : kam_map_table(fs, node, (kam_u32)index, run);
    if (s == KAM_FS_OK && run->block != 0 &&
        (run->block >= e->blocks || run->count > e->blocks - run->block))
        return KAM_FS_BROKEN;
    return s;
}

/* ---------------- files ---------------- */

/* A short link target stands in the inode, where a file has its map. */
static int kam_is_fast_link(const kam_node_t *node) {
    return node->type == KAM_NODE_LINK && node->size < KAM_EXT_MAP_BYTES &&
           !(node->flags & (KAM_EXT_EXTENTS | KAM_EXT_ENCRYPT));
}

/* A run of blocks to dst. A hole reads as zeros. */
static int kam_ext_copy(kam_fs_t *fs, const kam_run_t *run, kam_u64 in,
                        kam_u8 *dst, kam_u64 n) {
    kam_u64 i;
    if (run->block)
        return kam_blk_read(fs->blk, run->block * fs->u.ext.block + in, dst,
                            n);
    for (i = 0; i < n; i++)
        dst[i] = 0;
    return 0;
}

static kam_fs_status_t kam_ext_read(kam_fs_t *fs, const kam_node_t *node,
                                    kam_u64 at, kam_u8 *dst, kam_u64 n) {
    const kam_u32 size = fs->u.ext.block;
    if (kam_is_fast_link(node))
        return kam_blk_read(fs->blk, node->at + at, dst, n) ? KAM_FS_BROKEN
                                                            : KAM_FS_OK;
    while (n > 0) {
        kam_u64 in = at % size;
        kam_u64 now;
        kam_run_t run;
        kam_fs_status_t s = kam_ext_map(fs, node, at / size, &run);
        if (s != KAM_FS_OK)
            return s;
        now = run.count * size - in;
        if (now > n)
            now = n;
        if (kam_ext_copy(fs, &run, in, dst, now))
            return KAM_FS_BROKEN;
        dst += now;
        at += now;
        n -= now;
    }
    return KAM_FS_OK;
}

/* A hole or a block that was never written has no data to replace. */
static kam_fs_status_t kam_ext_where(kam_fs_t *fs, const kam_node_t *node,
                                     kam_u64 at, kam_u64 *byte) {
    const kam_ext_t *e = &fs->u.ext;
    kam_run_t run;
    kam_fs_status_t s;
    if ((e->incompat & KAM_INCOMPAT_RECOVER) ||
        (e->ro_compat & KAM_RO_SHARED) || (node->flags & KAM_EXT_NO_WRITE))
        return KAM_FS_UNSUPPORTED;
    s = kam_ext_map(fs, node, at / e->block, &run);
    if (s != KAM_FS_OK)
        return s;
    *byte = run.block * e->block + at % e->block;
    return run.block ? KAM_FS_OK : KAM_FS_UNSUPPORTED;
}

/* ---------------- directories ---------------- */

/* Length of the record at pos, or 0 when it cannot be right. The tables of
 * an indexed directory look like unused records to this walk. */
static kam_u32 kam_dir_record(const kam_ext_t *e, const kam_u8 *h,
                              kam_u64 pos, kam_u32 *name) {
    kam_u32 len = kam_le16(h + 4);
    kam_u32 left = e->block - (kam_u32)(pos % e->block);
    if (e->block == 65536u && (len == 65535u || len == 0))
        len = 65536u;
    *name = e->incompat & KAM_INCOMPAT_FILETYPE ? h[6] : kam_le16(h + 6);
    return len >= 8 && len % 4 == 0 && len <= left && *name <= len - 8 &&
                   *name <= 255
               ? len
               : 0;
}

static kam_fs_status_t kam_ext_next(kam_fs_t *fs, const kam_node_t *dir,
                                    kam_u64 *pos, kam_dirent_t *out) {
    while (*pos + 8 <= dir->size) {
        kam_u64 at = *pos;
        kam_u32 name = 0, len;
        kam_u8 h[8];
        kam_fs_status_t s = kam_ext_read(fs, dir, at, h, sizeof(h));
        if (s != KAM_FS_OK)
            return s;
        len = kam_dir_record(&fs->u.ext, h, at, &name);
        if (len == 0 || len > dir->size - at)
            return KAM_FS_BROKEN;
        *pos += len;
        if (kam_le32(h) == 0 || name == 0) /* unused */
            continue;
        s = kam_ext_read(fs, dir, at + 8, (kam_u8 *)out->name, name);
        out->name[name] = 0;
        out->alt[0] = 0;
        out->node.id = kam_le32(h);
        return s;
    }
    return KAM_FS_MISSING;
}

kam_fs_status_t kam_ext_mount(kam_fs_t *fs) {
    static const kam_fs_ops_t ops = {kam_ext_next, kam_ext_stat,
                                     kam_ext_read, kam_ext_where};
    kam_ext_t *e = &fs->u.ext;
    kam_u8 s[0x254];
    if (kam_blk_read(fs->blk, KAM_EXT_SUPER, s, sizeof(s)) ||
        kam_le16(s + 0x38) != KAM_EXT_MAGIC)
        return KAM_FS_MISSING;
    if (kam_le32(s + 0x18) > 6) /* blocks of 1KB to 64KB */
        return KAM_FS_BROKEN;
    e->block = 1024u << kam_le32(s + 0x18);
    kam_ext_super(e, s);
    if (e->incompat & ~KAM_INCOMPAT_KNOWN)
        return KAM_FS_UNSUPPORTED;
    if (!kam_ext_sane(e, fs->blk->bytes))
        return KAM_FS_BROKEN;
    kam_fs_uuid(fs->uuid, s + 0x68);
    kam_fs_label(fs->label, s + 0x78, 16);
    fs->ops = &ops;
    fs->type = "ext";
    fs->root.id = 2;
    if (kam_ext_stat(fs, &fs->root) != KAM_FS_OK ||
        fs->root.type != KAM_NODE_DIR)
        return KAM_FS_BROKEN;
    return KAM_FS_OK;
}

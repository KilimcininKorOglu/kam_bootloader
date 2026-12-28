/* KAM XFS reader, written from the "XFS Algorithms & Data Structures"
 * document of the XFS developers. Versions 4 and 5, all numbers big endian.
 *
 * The journal is not replayed: after a crash, a file that was being written
 * may be old or incomplete. Linux repairs it on its next start. */

#include "kam/fs.h"

#define KAM_XFS_MAGIC 0x58465342u /* XFSB */
#define KAM_XFS_SUPER 512u

#define KAM_XFS_V4_DIR2 0x2000u
#define KAM_XFS_V4_MORE 0x8000u
#define KAM_XFS_V4_FTYPE 0x200u
#define KAM_XFS_FTYPE 0x1u
/* ftype, sparse inodes, metadata UUID, large timestamps, large extent
 * counts, exchange range, parent pointers, metadata directory. Not known:
 * needs repair, zoned. */
#define KAM_XFS_KNOWN 0x1EFu

#define KAM_XFS_INODE 0x494Eu /* IN */
#define KAM_XFS_LOCAL 1u
#define KAM_XFS_EXTENTS 2u
#define KAM_XFS_BTREE 3u
#define KAM_XFS_REALTIME 0x1u /* di_flags */
#define KAM_XFS_NREXT64 0x10u /* di_flags2 */

#define KAM_XFS_LEVELS 16u
#define KAM_XFS_MAP4 0x424D4150u /* BMAP */
#define KAM_XFS_MAP5 0x424D4133u /* BMA3 */
#define KAM_XFS_LINK 0x58534C4Du /* XSLM */
#define KAM_XFS_LINK_HEAD 56u
#define KAM_XFS_BLOCK_MAX ((1ull << 54) - 1) /* of a file */

#define KAM_XFS_DIR_BLOCK4 0x58443242u /* XD2B: one block with its index */
#define KAM_XFS_DIR_BLOCK5 0x58444233u /* XDB3 */
#define KAM_XFS_DIR_DATA4 0x58443244u  /* XD2D */
#define KAM_XFS_DIR_DATA5 0x58444433u  /* XDD3 */
#define KAM_XFS_DIR_END (32ull << 30)  /* behind it is only the index */

/* What stat keeps in the flags of a node: the format of the data fork, the
 * realtime bit, the number of extents in the inode, the size of the fork. */
#define KAM_XFS_RT 0x10u
#define kam_xfs_format(node) ((node)->flags & 0xFu)
#define kam_xfs_extents(node) ((node)->flags >> 8 & 0xFFu)
#define kam_xfs_fork(node) ((node)->flags >> 16)

/* ---------------- addresses ---------------- */

/* A block number holds the allocation group in its upper bits. Returns the
 * number from the start of the volume when count blocks from there lie
 * inside of the group, else 0. Block 0 has the superblock, never a file. */
static kam_u64 kam_xfs_block(const kam_xfs_t *x, kam_u64 number,
                             kam_u64 count) {
    kam_u64 group = number >> x->group_log;
    kam_u64 in = number & ((1ull << x->group_log) - 1);
    kam_u64 block;
    if (group >= x->groups || in >= x->group_blocks ||
        count > x->group_blocks - in)
        return 0;
    block = group * x->group_blocks + in;
    return block < x->blocks && count <= x->blocks - block ? block : 0;
}

/* ---------------- inodes ---------------- */

static int kam_xfs_fork_flags(const kam_xfs_t *x, const kam_u8 *i,
                              kam_u32 core, kam_node_t *node) {
    kam_u32 room = x->inode_bytes - core;
    kam_u32 fork = i[82] ? i[82] * 8u : room; /* attributes come behind it */
    kam_u64 extents = kam_be32(i + 76);
    if (x->v5 && (kam_be64(i + 120) & KAM_XFS_NREXT64))
        extents = kam_be64(i + 24);
    if (fork > room || i[5] > 0xF)
        return 0;
    if (i[5] != KAM_XFS_EXTENTS)
        extents = 0;
    else if (extents > fork / 16)
        return 0;
    node->flags = i[5] | (kam_u32)extents << 8 | fork << 16;
    if (kam_be16(i + 90) & KAM_XFS_REALTIME)
        node->flags |= KAM_XFS_RT;
    return 1;
}

static kam_fs_status_t kam_xfs_stat(kam_fs_t *fs, kam_node_t *node) {
    const kam_xfs_t *x = &fs->u.xfs;
    kam_u64 block = kam_xfs_block(x, node->id >> x->inode_log, 1);
    kam_u64 index = node->id & ((1u << x->inode_log) - 1);
    kam_u32 core = x->v5 ? 176 : 100;
    kam_u8 i[128];
    node->at = block * x->block + index * x->inode_bytes;
    if (block == 0 || kam_blk_read(fs->blk, node->at, i, sizeof(i)) ||
        kam_be16(i) != KAM_XFS_INODE || (i[4] == 3) != x->v5 ||
        !kam_xfs_fork_flags(x, i, core, node))
        return KAM_FS_BROKEN;
    node->type = kam_mode_type(kam_be16(i + 2));
    node->at += core;
    node->size = kam_be64(i + 56);
    return KAM_FS_OK;
}

/* ---------------- block maps ---------------- */

/* Records that are sorted by the file block where they start. */
typedef struct kam_xfs_list {
    kam_u64 at;     /* byte address of the first */
    kam_u32 count;
    kam_u32 bytes;  /* of one: 8 for a key, 16 for an extent */
} kam_xfs_list_t;

/* Number of records that start at or before want, -1 = read error. *next
 * becomes the start of the one behind them. */
static int kam_xfs_pick(kam_fs_t *fs, const kam_xfs_list_t *l, kam_u64 want,
                        kam_u64 *next) {
    kam_u32 lo = 0, hi = l->count;
    while (lo < hi) {
        kam_u32 mid = (lo + hi) / 2;
        kam_u8 raw[8];
        kam_u64 start;
        if (kam_blk_read(fs->blk, l->at + (kam_u64)mid * l->bytes, raw, 8))
            return -1;
        start = kam_be64(raw);
        if (l->bytes == 16) /* the flag, then 54 bits */
            start = start << 1 >> 10;
        if (start <= want) {
            lo = mid + 1;
        } else {
            hi = mid;
            *next = start;
        }
    }
    return (int)lo;
}

/* Nothing on the disk up to the file block next. */
static kam_fs_status_t kam_xfs_hole(kam_u64 want, kam_u64 next,
                                    kam_run_t *run) {
    run->block = 0;
    run->count = next > want ? next - want : 1;
    if (run->count > 0xFFFFFFFFu)
        run->count = 0xFFFFFFFFu;
    return KAM_FS_OK;
}

static kam_fs_status_t kam_xfs_leaf(kam_fs_t *fs, const kam_xfs_list_t *l,
                                    kam_u64 want, kam_u64 next,
                                    kam_run_t *run) {
    int n = kam_xfs_pick(fs, l, want, &next);
    kam_u64 high, low, skip, count;
    kam_u8 raw[16];
    if (n < 0 || (n > 0 && kam_blk_read(fs->blk,
                                        l->at + (kam_u64)(n - 1) * 16, raw,
                                        sizeof(raw))))
        return KAM_FS_BROKEN;
    if (n == 0)
        return kam_xfs_hole(want, next, run);
    high = kam_be64(raw);
    low = kam_be64(raw + 8);
    count = low & 0x1FFFFFu;
    skip = want - (high << 1 >> 10);
    if (skip >= count)
        return kam_xfs_hole(want, next, run);
    if (high >> 63) /* allocated, but never written */
        return kam_xfs_hole(want, want + count - skip, run);
    run->block =
        kam_xfs_block(&fs->u.xfs, (high & 0x1FFu) << 43 | low >> 21, count);
    if (run->block == 0)
        return KAM_FS_BROKEN;
    run->block += skip;
    run->count = count - skip;
    return KAM_FS_OK;
}

/* A node of the extent tree. Its keys fill the first half of the room, the
 * block numbers the second one. */
typedef struct kam_xfs_tree {
    kam_xfs_list_t keys;
    kam_u32 level;
    kam_u32 room; /* records that fit */
} kam_xfs_tree_t;

static int kam_xfs_root(kam_fs_t *fs, const kam_node_t *node,
                        kam_xfs_tree_t *t) {
    kam_u8 h[4];
    if (kam_xfs_fork(node) < 20 || kam_blk_read(fs->blk, node->at, h, 4))
        return 0;
    t->level = kam_be16(h);
    t->room = (kam_xfs_fork(node) - 4) / 16;
    t->keys.count = kam_be16(h + 2);
    t->keys.at = node->at + 4;
    t->keys.bytes = 8;
    return t->level > 0 && t->level < KAM_XFS_LEVELS &&
           t->keys.count <= t->room;
}

/* Go to the child in this block, which is one level lower. */
static int kam_xfs_down(kam_fs_t *fs, kam_u64 number, kam_xfs_tree_t *t) {
    const kam_xfs_t *x = &fs->u.xfs;
    kam_u64 at = kam_xfs_block(x, number, 1) * x->block;
    kam_u32 head = x->v5 ? 72 : 24;
    kam_u8 h[8];
    if (at == 0 || kam_blk_read(fs->blk, at, h, sizeof(h)) ||
        kam_be32(h) != (x->v5 ? KAM_XFS_MAP5 : KAM_XFS_MAP4) ||
        kam_be16(h + 4) != t->level - 1)
        return 0;
    t->level--;
    t->room = (x->block - head) / 16;
    t->keys.count = kam_be16(h + 6);
    t->keys.at = at + head;
    t->keys.bytes = t->level ? 8 : 16;
    return t->keys.count <= t->room;
}

static kam_fs_status_t kam_xfs_tree(kam_fs_t *fs, const kam_node_t *node,
                                    kam_u64 want, kam_run_t *run) {
    kam_u64 next = KAM_XFS_BLOCK_MAX;
    kam_xfs_tree_t t;
    if (!kam_xfs_root(fs, node, &t))
        return KAM_FS_BROKEN;
    while (t.level > 0) {
        int n = kam_xfs_pick(fs, &t.keys, want, &next);
        kam_u8 raw[8];
        if (n == 0)
            return kam_xfs_hole(want, next, run);
        if (n < 0 ||
            kam_blk_read(fs->blk,
                         t.keys.at + ((kam_u64)t.room + (kam_u32)n - 1) * 8,
                         raw, 8) ||
            !kam_xfs_down(fs, kam_be64(raw), &t))
            return KAM_FS_BROKEN;
    }
    return kam_xfs_leaf(fs, &t.keys, want, next, run);
}

static kam_fs_status_t kam_xfs_map(kam_fs_t *fs, const kam_node_t *node,
                                   kam_u64 index, kam_run_t *run) {
    kam_xfs_list_t list = {node->at, kam_xfs_extents(node), 16};
    if (node->flags & KAM_XFS_RT) /* the data is on another device */
        return KAM_FS_UNSUPPORTED;
    if (index >= KAM_XFS_BLOCK_MAX)
        return KAM_FS_BROKEN;
    if (kam_xfs_format(node) == KAM_XFS_EXTENTS)
        return kam_xfs_leaf(fs, &list, index, KAM_XFS_BLOCK_MAX, run);
    if (kam_xfs_format(node) == KAM_XFS_BTREE)
        return kam_xfs_tree(fs, node, index, run);
    return KAM_FS_BROKEN;
}

/* ---------------- files ---------------- */

/* A link target outside of the inode. On version 5 every extent of it
 * starts with a header. */
static kam_fs_status_t kam_xfs_link(kam_fs_t *fs, const kam_node_t *node,
                                    kam_u64 at, kam_u8 *dst, kam_u64 n) {
    const kam_u32 size = fs->u.xfs.block;
    kam_u64 index = 0, first = 0; /* target bytes before this extent */
    while (n > 0) {
        kam_run_t run;
        kam_fs_status_t s = kam_xfs_map(fs, node, index, &run);
        kam_u64 room, now;
        kam_u8 h[4];
        if (s != KAM_FS_OK)
            return s;
        if (run.block == 0 || kam_blk_read(fs->blk, run.block * size, h, 4) ||
            kam_be32(h) != KAM_XFS_LINK)
            return KAM_FS_BROKEN;
        room = run.count * size - KAM_XFS_LINK_HEAD;
        if (at < first + room) {
            now = first + room - at;
            if (now > n)
                now = n;
            if (kam_blk_read(fs->blk,
                             run.block * size + KAM_XFS_LINK_HEAD + at - first,
                             dst, now))
                return KAM_FS_BROKEN;
            dst += now;
            at += now;
            n -= now;
        }
        first += room;
        index += run.count;
    }
    return KAM_FS_OK;
}

static kam_fs_status_t kam_xfs_read(kam_fs_t *fs, const kam_node_t *node,
                                    kam_u64 at, kam_u8 *dst, kam_u64 n) {
    if (kam_xfs_format(node) == KAM_XFS_LOCAL) {
        kam_u32 fork = kam_xfs_fork(node);
        if (at > fork || n > fork - at ||
            kam_blk_read(fs->blk, node->at + at, dst, n))
            return KAM_FS_BROKEN;
        return KAM_FS_OK;
    }
    if (node->type == KAM_NODE_LINK && fs->u.xfs.v5)
        return kam_xfs_link(fs, node, at, dst, n);
    return kam_fs_read_map(fs, kam_xfs_map, fs->u.xfs.block, node, at, dst,
                           n);
}

/* A write in place would be lost when the journal holds a newer copy, and
 * whether it does cannot be seen without reading all of it. */
static kam_fs_status_t kam_xfs_where(kam_fs_t *fs, const kam_node_t *node,
                                     kam_u64 at, kam_u64 *byte) {
    (void)fs;
    (void)node;
    (void)at;
    (void)byte;
    return KAM_FS_UNSUPPORTED;
}

/* ---------------- directories ---------------- */

static kam_fs_status_t kam_xfs_name(kam_fs_t *fs, const kam_node_t *dir,
                                    kam_u64 at, kam_u32 n,
                                    kam_dirent_t *out) {
    out->name[n] = 0;
    out->alt[0] = 0;
    return kam_xfs_read(fs, dir, at, (kam_u8 *)out->name, n);
}

/* A short directory stands in the inode: count, count of 8-byte inode
 * numbers, parent, then length, tag, name, type and number of each entry. */
static kam_fs_status_t kam_xfs_next_short(kam_fs_t *fs, const kam_node_t *dir,
                                          kam_u64 *pos, kam_dirent_t *out) {
    kam_u32 number, name, len;
    kam_u8 h[2], raw[8];
    kam_fs_status_t s = kam_xfs_read(fs, dir, 0, h, 2);
    if (s != KAM_FS_OK)
        return s;
    number = h[1] ? 8 : 4;
    if (*pos == 0)
        *pos = 2 + number;
    if (*pos >= dir->size)
        return KAM_FS_MISSING;
    if (kam_xfs_read(fs, dir, *pos, h, 1) != KAM_FS_OK)
        return KAM_FS_BROKEN;
    name = h[0];
    len = 3 + name + fs->u.xfs.ftype + number;
    if (name == 0 || len > dir->size - *pos ||
        kam_xfs_read(fs, dir, *pos + len - number, raw, number) != KAM_FS_OK)
        return KAM_FS_BROKEN;
    out->node.id = number == 8 ? kam_be64(raw) : kam_be32(raw);
    s = kam_xfs_name(fs, dir, *pos + 3, name, out);
    *pos += len;
    return s;
}

/* The entries of a directory block lie from *head to *end. */
static kam_fs_status_t kam_xfs_dir_block(kam_fs_t *fs, const kam_node_t *dir,
                                         kam_u64 start, kam_u32 *head,
                                         kam_u32 *end) {
    const kam_xfs_t *x = &fs->u.xfs;
    kam_u32 magic, count;
    kam_u8 raw[4];
    kam_fs_status_t s = kam_xfs_read(fs, dir, start, raw, 4);
    if (s != KAM_FS_OK)
        return s;
    magic = kam_be32(raw);
    *head = x->v5 ? 64 : 16;
    *end = x->dir_bytes;
    if (magic == (x->v5 ? KAM_XFS_DIR_DATA5 : KAM_XFS_DIR_DATA4))
        return KAM_FS_OK;
    if (magic != (x->v5 ? KAM_XFS_DIR_BLOCK5 : KAM_XFS_DIR_BLOCK4))
        return KAM_FS_BROKEN;
    s = kam_xfs_read(fs, dir, start + x->dir_bytes - 8, raw, 4);
    count = kam_be32(raw);
    if (s != KAM_FS_OK || count > (x->dir_bytes - *head - 8) / 8)
        return KAM_FS_BROKEN;
    *end = x->dir_bytes - 8 - count * 8;
    return KAM_FS_OK;
}

/* The record at pos, with room bytes to the end of its block. *pos moves
 * behind it. MISSING = it is unused. */
static kam_fs_status_t kam_xfs_record(kam_fs_t *fs, const kam_node_t *dir,
                                      kam_u64 *pos, kam_u64 room,
                                      kam_dirent_t *out) {
    kam_u64 at = *pos;
    kam_u8 h[9];
    kam_u32 len;
    int unused;
    if (kam_xfs_read(fs, dir, at, h, sizeof(h)) != KAM_FS_OK)
        return KAM_FS_BROKEN;
    unused = kam_be16(h) == 0xFFFFu;
    len = unused ? kam_be16(h + 2)
                 : (8 + 1 + h[8] + fs->u.xfs.ftype + 2 + 7) & ~7u;
    if (len < 8 || len % 8 != 0 || len > room || (!unused && h[8] == 0))
        return KAM_FS_BROKEN;
    *pos += len;
    if (unused)
        return KAM_FS_MISSING;
    out->node.id = kam_be64(h);
    return kam_xfs_name(fs, dir, at + 9, h[8], out);
}

/* Move *pos over a hole to the next directory block. 1 = it moved. */
static kam_fs_status_t kam_xfs_skip(kam_fs_t *fs, const kam_node_t *dir,
                                    kam_u64 *pos, int *moved) {
    const kam_xfs_t *x = &fs->u.xfs;
    kam_run_t run;
    kam_fs_status_t s = kam_xfs_map(fs, dir, *pos / x->block, &run);
    *moved = s == KAM_FS_OK && run.block == 0;
    if (*moved) {
        *pos += run.count * x->block + x->dir_bytes - 1;
        *pos -= *pos % x->dir_bytes;
    }
    return s;
}

static kam_fs_status_t kam_xfs_next_block(kam_fs_t *fs, const kam_node_t *dir,
                                          kam_u64 *pos, kam_dirent_t *out) {
    const kam_u32 size = fs->u.xfs.dir_bytes;
    while (*pos < dir->size && *pos < KAM_XFS_DIR_END) {
        kam_u64 start = *pos - *pos % size;
        kam_u32 head = 0, end = 0;
        int hole = 0;
        kam_fs_status_t s = KAM_FS_OK;
        if (*pos == start)
            s = kam_xfs_skip(fs, dir, pos, &hole);
        if (hole)
            continue;
        if (s == KAM_FS_OK)
            s = kam_xfs_dir_block(fs, dir, start, &head, &end);
        if (s != KAM_FS_OK)
            return s;
        if (*pos == start)
            *pos += head;
        if (*pos + 16 > start + end) { /* no entry is shorter */
            *pos = start + size;
            continue;
        }
        s = kam_xfs_record(fs, dir, pos, start + end - *pos, out);
        if (s != KAM_FS_MISSING)
            return s;
    }
    return KAM_FS_MISSING;
}

static kam_fs_status_t kam_xfs_next(kam_fs_t *fs, const kam_node_t *dir,
                                    kam_u64 *pos, kam_dirent_t *out) {
    return kam_xfs_format(dir) == KAM_XFS_LOCAL
               ? kam_xfs_next_short(fs, dir, pos, out)
               : kam_xfs_next_block(fs, dir, pos, out);
}

/* ---------------- volume ---------------- */

/* 0 = a feature that this reader does not have. */
static int kam_xfs_features(kam_xfs_t *x, const kam_u8 *s) {
    kam_u32 version = kam_be16(s + 100);
    x->v5 = (version & 0xFu) == 5;
    if (x->v5) {
        x->ftype = kam_be32(s + 216) & KAM_XFS_FTYPE;
        return !(kam_be32(s + 216) & ~KAM_XFS_KNOWN);
    }
    x->ftype = (version & KAM_XFS_V4_MORE) &&
               (kam_be32(s + 200) & KAM_XFS_V4_FTYPE);
    return (version & 0xFu) == 4 && (version & KAM_XFS_V4_DIR2);
}

/* Both logarithms and sizes are on the disk. They have to agree. */
static int kam_xfs_sizes(kam_xfs_t *x, const kam_u8 *s) {
    kam_u32 block_log = s[120], inode_log = s[122];
    if (block_log < 9 || block_log > 16 || inode_log < 8 || inode_log > 11)
        return 0;
    if (s[123] + inode_log != block_log || s[192] > 16 - block_log)
        return 0;
    x->block = 1u << block_log;
    x->inode_bytes = 1u << inode_log;
    x->inode_log = s[123];
    x->dir_bytes = x->block << s[192];
    return kam_be32(s + 4) == x->block && kam_be16(s + 104) == x->inode_bytes &&
           x->inode_bytes >= (x->v5 ? 512u : 256u);
}

static int kam_xfs_groups(kam_xfs_t *x, const kam_u8 *s, kam_u64 bytes) {
    x->blocks = kam_be64(s + 8);
    x->group_blocks = kam_be32(s + 84);
    x->groups = kam_be32(s + 88);
    x->group_log = s[124];
    return x->group_log < 32 && x->group_blocks != 0 &&
           x->group_blocks <= 1ull << x->group_log &&
           x->blocks <= bytes / x->block;
}

kam_fs_status_t kam_xfs_mount(kam_fs_t *fs) {
    static const kam_fs_ops_t ops = {kam_xfs_next, kam_xfs_stat, kam_xfs_read,
                                     kam_xfs_where, 0};
    kam_xfs_t *x = &fs->u.xfs;
    kam_u8 s[KAM_XFS_SUPER];
    if (kam_blk_read(fs->blk, 0, s, sizeof(s)) ||
        kam_be32(s) != KAM_XFS_MAGIC)
        return KAM_FS_MISSING;
    if (!kam_xfs_features(x, s))
        return KAM_FS_UNSUPPORTED;
    if (!kam_xfs_sizes(x, s) || !kam_xfs_groups(x, s, fs->blk->bytes))
        return KAM_FS_BROKEN;
    kam_fs_uuid(fs->uuid, s + 32);
    kam_fs_label(fs->label, s + 108, 12);
    fs->ops = &ops;
    fs->type = "xfs";
    fs->root.id = kam_be64(s + 56);
    if (kam_xfs_stat(fs, &fs->root) != KAM_FS_OK ||
        fs->root.type != KAM_NODE_DIR)
        return KAM_FS_BROKEN;
    return KAM_FS_OK;
}

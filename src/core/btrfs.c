/* KAM btrfs reader. The structures are those of the "On-disk Format" document
 * of btrfs, all numbers little endian.
 *
 * Paths start at the top of the volume, so a subvolume is a directory there:
 * /@/boot/vmlinuz. The log tree is not replayed: after a crash, a file that
 * was synced in the last seconds may be old. Linux reads it on its next
 * start. */

#include "kam/btrfs.h"
#include "kam/unpack.h"

#define KAM_BTRFS_SUPER 0x10000u
#define KAM_BTRFS_SUPER_BYTES 4096u
/* Backrefs, default subvolume, mixed groups, lzo, zstd, large metadata,
 * extended refs, RAID 5 and 6 (refused where they are used), skinny metadata,
 * no holes, metadata UUID, RAID 1 with 3 and 4 copies, simple quotas. Not
 * known: zoned, extent tree v2, raid stripe tree, remap tree. */
#define KAM_BTRFS_KNOWN 0x10FFFull

#define KAM_BTRFS_NODE_HEAD 101u
#define KAM_BTRFS_ITEM 25u
#define KAM_BTRFS_POINTER 33u
#define KAM_BTRFS_LEVELS 8u

#define KAM_BTRFS_INODE_ITEM 1u
#define KAM_BTRFS_INODE_REF 12u
#define KAM_BTRFS_DIR_ITEM 84u
#define KAM_BTRFS_DIR_INDEX 96u
#define KAM_BTRFS_EXTENT 108u
#define KAM_BTRFS_ROOT_ITEM 132u
#define KAM_BTRFS_ROOT_BACKREF 144u
#define KAM_BTRFS_ROOT_REF 156u
#define KAM_BTRFS_CHUNK_ITEM 228u

#define KAM_BTRFS_TOP 5u   /* the subvolume that holds all others */
#define KAM_BTRFS_FIRST 256u /* its directory, and that of each other one */
#define KAM_BTRFS_LAST (~(kam_u64)0)

#define KAM_BTRFS_STRIPE 65536u
#define KAM_BTRFS_RAID0 0x8u
#define KAM_BTRFS_COPIES 0x630u /* RAID1, DUP, RAID1 with 3 and 4 copies */
#define KAM_BTRFS_RAID10 0x40u
#define KAM_BTRFS_TYPES 0x7u /* data, system, metadata */

#define KAM_BTRFS_PACKED_MAX 0x20000u /* 128KB, packed or not */
#define KAM_BTRFS_INLINE_AT 21u
#define KAM_BTRFS_EXTENT_BYTES 53u

/* A subvolume in a snapshot of its parent is an empty directory there. */
#define KAM_BTRFS_EMPTY 1u

/* ---------------- work memory ---------------- */

/* One set for all volumes. kam_btrfs_mount empties it, so a volume that comes
 * later at the same address finds nothing of the one before. */
#define KAM_BTRFS_POOL 0x40000u
#define KAM_BTRFS_SLOTS 16u

typedef struct kam_bnode {
    const kam_fs_t *fs; /* 0 = free */
    kam_u64 logical;
} kam_bnode_t;

static kam_u8 kam_bt_pool[KAM_BTRFS_POOL];
static kam_bnode_t kam_bt_slot[KAM_BTRFS_SLOTS];
static kam_u32 kam_bt_next;

static kam_u8 kam_bt_packed[KAM_BTRFS_PACKED_MAX];
static kam_u8 kam_bt_plain[KAM_BTRFS_PACKED_MAX];
static kam_bnode_t kam_bt_extent; /* the one in kam_bt_plain */

/* The members of volumes on more than one disk. */
static kam_btrfs_dev_t kam_bt_devs[KAM_BTRFS_DEVS];
static kam_u32 kam_bt_dev_count;
static kam_blk_t kam_bt_blk; /* the member read last */
static const kam_btrfs_dev_t *kam_bt_blk_of;

static void kam_bt_forget(void) {
    kam_u32 i;
    for (i = 0; i < KAM_BTRFS_SLOTS; i++)
        kam_bt_slot[i].fs = 0;
    kam_bt_extent.fs = 0;
}

static int kam_bt_same(const kam_u8 *a, const kam_u8 *b, kam_usize n) {
    while (n-- > 0) {
        if (*a++ != *b++)
            return 0;
    }
    return 1;
}

static void kam_bt_copy(kam_u8 *dst, const kam_u8 *src, kam_usize n) {
    while (n-- > 0)
        *dst++ = *src++;
}

static void kam_bt_zero(kam_u8 *dst, kam_u64 n) {
    while (n-- > 0)
        *dst++ = 0;
}

/* CRC-32C. The volume may use another checksum (type 0 is this one). */
static int kam_bt_sum_ok(kam_u32 type, const kam_u8 *p, kam_usize n) {
    kam_u32 crc = ~0u;
    kam_usize i;
    int bit;
    if (type != 0)
        return 1;
    for (i = 32; i < n; i++) {
        crc ^= p[i];
        for (bit = 0; bit < 8; bit++)
            crc = crc >> 1 ^ (crc & 1 ? 0x82F63B78u : 0);
    }
    return ~crc == kam_le32(p);
}

/* ---------------- devices ---------------- */

static int kam_bt_super(kam_blk_t *b, kam_u8 *s) {
    static const kam_u8 magic[8] = {'_', 'B', 'H', 'R', 'f', 'S', '_', 'M'};
    return kam_blk_read(b, KAM_BTRFS_SUPER, s, KAM_BTRFS_SUPER_BYTES) == 0 &&
           kam_bt_same(s + 64, magic, sizeof(magic)) &&
           kam_bt_sum_ok(kam_le16(s + 196), s, KAM_BTRFS_SUPER_BYTES);
}

int kam_btrfs_add(kam_blk_t *b) {
    kam_u8 *s = kam_bt_plain;
    kam_btrfs_dev_t *d = &kam_bt_devs[kam_bt_dev_count];
    kam_bt_extent.fs = 0;
    if (kam_bt_dev_count == KAM_BTRFS_DEVS || !kam_bt_super(b, s) ||
        kam_le64(s + 136) < 2)
        return 0;
    d->read = b->read;
    d->ctx = b->ctx;
    d->start = b->start;
    d->sectors = b->bytes / KAM_SECTOR;
    d->id = kam_le64(s + 201);
    d->generation = kam_le64(s + 72);
    kam_bt_copy(d->fsid, s + 32, sizeof(d->fsid));
    kam_bt_dev_count++;
    return 1;
}

kam_btrfs_dev_t *kam_btrfs_last(void) {
    return kam_bt_dev_count ? &kam_bt_devs[kam_bt_dev_count - 1] : 0;
}

void kam_btrfs_reset(void) {
    kam_bt_dev_count = 0;
    kam_bt_blk_of = 0;
    kam_bt_forget();
}

/* The member with this number, 0 = it is not there. A copy of a disk has the
 * same number: the first one counts. */
static const kam_btrfs_dev_t *kam_bt_member(const kam_btrfs_t *x, kam_u64 id) {
    kam_u32 i;
    for (i = 0; i < kam_bt_dev_count; i++) {
        if (kam_bt_devs[i].id == id &&
            kam_bt_same(kam_bt_devs[i].fsid, x->fsid, sizeof(x->fsid)))
            return &kam_bt_devs[i];
    }
    return 0;
}

/* 1 = this member missed the last changes, so its copy may be an old one. */
static int kam_bt_stale(const kam_btrfs_t *x, kam_u64 id) {
    const kam_btrfs_dev_t *d = kam_bt_member(x, id);
    return x->devices > 1 && d && d->generation < x->generation;
}

static int kam_bt_dev_read(kam_fs_t *fs, kam_u64 id, kam_u64 at, kam_u8 *dst,
                           kam_u64 n) {
    const kam_btrfs_t *x = &fs->u.btrfs;
    const kam_btrfs_dev_t *d;
    if (x->devices == 1)
        return id == x->self ? kam_blk_read(fs->blk, at, dst, n) : 1;
    d = kam_bt_member(x, id);
    if (!d)
        return 1;
    if (kam_bt_blk_of != d) {
        kam_blk_init(&kam_bt_blk, d->read, d->ctx, d->start, d->sectors);
        kam_bt_blk_of = d;
    }
    return kam_blk_read(&kam_bt_blk, at, dst, n);
}

/* ---------------- chunks ---------------- */

/* Read the item of a chunk. It has bytes bytes. */
static kam_fs_status_t kam_bt_chunk(kam_bchunk_t *c, kam_u64 start,
                                    const kam_u8 *p, kam_u32 bytes) {
    kam_u32 i;
    if (bytes < 80)
        return KAM_FS_BROKEN;
    c->start = start;
    c->length = kam_le64(p);
    c->type = kam_le64(p + 24);
    c->stripes = kam_le16(p + 44);
    c->sub = kam_le16(p + 46);
    if (c->stripes > KAM_BTRFS_STRIPES)
        return KAM_FS_UNSUPPORTED;
    if (c->stripes == 0 || bytes < 48 + c->stripes * 32 ||
        kam_le64(p + 16) != KAM_BTRFS_STRIPE || c->length == 0 ||
        c->length > KAM_BTRFS_LAST - start)
        return KAM_FS_BROKEN;
    for (i = 0; i < c->stripes; i++) {
        c->dev[i] = kam_le64(p + 48 + i * 32);
        c->at[i] = kam_le64(p + 56 + i * 32);
    }
    return KAM_FS_OK;
}

/* How many copies of its data a chunk has. 0 = a kind that KAM cannot read. */
static kam_u32 kam_bt_copies(const kam_bchunk_t *c) {
    kam_u64 kind = c->type & ~(kam_u64)KAM_BTRFS_TYPES;
    if (kind == 0 || kind == KAM_BTRFS_RAID0)
        return 1;
    if (kind == KAM_BTRFS_RAID10)
        return c->sub != 0 && c->stripes % c->sub == 0 ? c->sub : 0;
    return (kind & ~(kam_u64)KAM_BTRFS_COPIES) == 0 ? c->stripes : 0;
}

/* A piece in a row on one disk. */
typedef struct kam_bpiece {
    kam_u64 dev;
    kam_u64 at;
    kam_u64 bytes;
} kam_bpiece_t;

static void kam_bt_place(const kam_bchunk_t *c, kam_u64 in, kam_u32 copy,
                         kam_bpiece_t *out) {
    kam_u64 number = in / KAM_BTRFS_STRIPE;
    kam_u64 columns = c->type & KAM_BTRFS_RAID10  ? c->stripes / c->sub
                      : c->type & KAM_BTRFS_RAID0 ? c->stripes
                                                  : 0;
    kam_u64 index = copy;
    out->at = in;
    out->bytes = c->length - in;
    if (columns) {
        index += number % columns * (c->stripes / columns);
        out->at = number / columns * KAM_BTRFS_STRIPE + in % KAM_BTRFS_STRIPE;
        out->bytes = KAM_BTRFS_STRIPE - in % KAM_BTRFS_STRIPE;
        if (out->bytes > c->length - in)
            out->bytes = c->length - in;
    }
    out->dev = c->dev[index];
    out->at += c->at[index];
}

/* ---------------- trees ---------------- */

typedef struct kam_bkey {
    kam_u64 id;
    kam_u64 offset;
    kam_u32 type;
} kam_bkey_t;

/* What a search found. data points into the pool: it is valid until the next
 * node is read. */
typedef struct kam_bitem {
    kam_bkey_t key;
    const kam_u8 *data;
    kam_u32 bytes;
    int more;        /* there is a key behind this one: */
    kam_bkey_t next;
} kam_bitem_t;

static kam_bkey_t kam_bt_key(kam_u64 id, kam_u32 type, kam_u64 offset) {
    kam_bkey_t k;
    k.id = id;
    k.type = type;
    k.offset = offset;
    return k;
}

static kam_bkey_t kam_bt_key_at(const kam_u8 *p) {
    return kam_bt_key(kam_le64(p), p[8], kam_le64(p + 9));
}

static int kam_bt_after(const kam_bkey_t *a, const kam_bkey_t *b) {
    if (a->id != b->id)
        return a->id > b->id;
    if (a->type != b->type)
        return a->type > b->type;
    return a->offset > b->offset;
}

static int kam_bt_equal(const kam_bkey_t *a, const kam_bkey_t *b) {
    return a->id == b->id && a->type == b->type && a->offset == b->offset;
}

static kam_fs_status_t kam_bt_find_chunk(kam_fs_t *fs, kam_u64 logical,
                                         int system, kam_bchunk_t *out);

/* Read n bytes at a logical address. Copies are counted from 0 on. MISSING =
 * there is no such copy. */
static kam_fs_status_t kam_bt_read_copy(kam_fs_t *fs, kam_u64 logical,
                                        kam_u32 copy, int system, kam_u8 *dst,
                                        kam_u64 n) {
    while (n > 0) {
        kam_bchunk_t c;
        kam_bpiece_t p;
        kam_fs_status_t s = kam_bt_find_chunk(fs, logical, system, &c);
        if (s != KAM_FS_OK)
            return s;
        if (kam_bt_copies(&c) == 0)
            return KAM_FS_UNSUPPORTED;
        if (copy >= kam_bt_copies(&c))
            return KAM_FS_MISSING;
        kam_bt_place(&c, logical - c.start, copy, &p);
        if (p.bytes > n)
            p.bytes = n;
        if (kam_bt_dev_read(fs, p.dev, p.at, dst, p.bytes))
            return KAM_FS_BROKEN;
        dst += p.bytes;
        logical += p.bytes;
        n -= p.bytes;
    }
    return KAM_FS_OK;
}

/* The head of a node says what the one who points to it says. */
static int kam_bt_node_ok(const kam_btrfs_t *x, const kam_u8 *p,
                          const kam_btree_t *want) {
    kam_u32 record = want->level ? KAM_BTRFS_POINTER : KAM_BTRFS_ITEM;
    return kam_le64(p + 48) == want->at && p[100] == want->level &&
           kam_le64(p + 80) == want->generation &&
           kam_le32(p + 96) <= (x->node - KAM_BTRFS_NODE_HEAD) / record;
}

static kam_fs_status_t kam_bt_load(kam_fs_t *fs, const kam_btree_t *want,
                                   kam_u8 *p) {
    kam_fs_status_t s = KAM_FS_BROKEN;
    kam_u32 copy;
    for (copy = 0; copy < KAM_BTRFS_STRIPES; copy++) {
        kam_fs_status_t now = kam_bt_read_copy(fs, want->at, copy,
                                               want->system, p,
                                               fs->u.btrfs.node);
        if (now == KAM_FS_OK && kam_bt_node_ok(&fs->u.btrfs, p, want) &&
            kam_bt_sum_ok(fs->u.btrfs.sum, p, fs->u.btrfs.node))
            return KAM_FS_OK;
        if (now == KAM_FS_MISSING)
            break;
        if (now == KAM_FS_UNSUPPORTED)
            s = now;
    }
    return s;
}

/* The node that want describes, from the pool or from the disk. */
static kam_fs_status_t kam_bt_node(kam_fs_t *fs, const kam_btree_t *want,
                                   const kam_u8 **out) {
    kam_u32 size = fs->u.btrfs.node, i;
    kam_u32 slots = KAM_BTRFS_POOL / size;
    kam_fs_status_t s;
    if (slots > KAM_BTRFS_SLOTS)
        slots = KAM_BTRFS_SLOTS;
    for (i = 0; i < slots; i++) {
        *out = kam_bt_pool + i * size;
        if (kam_bt_slot[i].fs == fs && kam_bt_slot[i].logical == want->at)
            return kam_bt_node_ok(&fs->u.btrfs, *out, want) ? KAM_FS_OK
                                                            : KAM_FS_BROKEN;
    }
    i = kam_bt_next % slots;
    kam_bt_next = i + 1;
    s = kam_bt_load(fs, want, kam_bt_pool + i * size);
    kam_bt_slot[i].fs = s == KAM_FS_OK ? fs : 0;
    kam_bt_slot[i].logical = want->at;
    *out = kam_bt_pool + i * size;
    return s;
}

/* Number of records whose key is at or before want. */
static kam_u32 kam_bt_pick(const kam_u8 *node, kam_u32 record,
                           const kam_bkey_t *want, kam_bitem_t *out) {
    kam_u32 lo = 0, hi = kam_le32(node + 96);
    while (lo < hi) {
        kam_u32 mid = (lo + hi) / 2;
        kam_bkey_t k =
            kam_bt_key_at(node + KAM_BTRFS_NODE_HEAD + mid * record);
        if (kam_bt_after(&k, want)) {
            hi = mid;
            out->next = k;
            out->more = 1;
        } else {
            lo = mid + 1;
        }
    }
    return lo;
}

static kam_fs_status_t kam_bt_leaf(const kam_btrfs_t *x, const kam_u8 *node,
                                   kam_u32 count, kam_bitem_t *out) {
    kam_u32 room = x->node - KAM_BTRFS_NODE_HEAD, at;
    const kam_u8 *p;
    if (count == 0)
        return KAM_FS_MISSING;
    p = node + KAM_BTRFS_NODE_HEAD + (count - 1) * KAM_BTRFS_ITEM;
    at = kam_le32(p + 17);
    out->bytes = kam_le32(p + 21);
    if (at > room || out->bytes > room - at)
        return KAM_FS_BROKEN;
    out->key = kam_bt_key_at(p);
    out->data = node + KAM_BTRFS_NODE_HEAD + at;
    return KAM_FS_OK;
}

/* The last item at or before want. MISSING = there is none, but out->next
 * may still name the first one. */
static kam_fs_status_t kam_bt_find(kam_fs_t *fs, const kam_btree_t *tree,
                                   const kam_bkey_t *want, kam_bitem_t *out) {
    kam_btree_t t = *tree;
    const kam_u8 *node;
    out->more = 0;
    for (;;) {
        kam_fs_status_t s = kam_bt_node(fs, &t, &node);
        kam_u32 n;
        if (s != KAM_FS_OK)
            return s;
        n = kam_bt_pick(node, t.level ? KAM_BTRFS_POINTER : KAM_BTRFS_ITEM,
                        want, out);
        if (t.level == 0)
            return kam_bt_leaf(&fs->u.btrfs, node, n, out);
        if (n == 0)
            return KAM_FS_MISSING;
        node += KAM_BTRFS_NODE_HEAD + (n - 1) * KAM_BTRFS_POINTER;
        t.at = kam_le64(node + 17);
        t.generation = kam_le64(node + 25);
        t.level--;
    }
}

/* The item with exactly this key and at least bytes bytes. */
static kam_fs_status_t kam_bt_get(kam_fs_t *fs, const kam_btree_t *tree,
                                  kam_bkey_t want, kam_u32 bytes,
                                  kam_bitem_t *out) {
    kam_fs_status_t s = kam_bt_find(fs, tree, &want, out);
    if (s != KAM_FS_OK)
        return s;
    if (!kam_bt_equal(&out->key, &want))
        return KAM_FS_MISSING;
    return out->bytes < bytes ? KAM_FS_BROKEN : KAM_FS_OK;
}

/* The first item of this kind for want.id, with an offset from want.offset
 * on. */
static kam_fs_status_t kam_bt_from(kam_fs_t *fs, const kam_btree_t *tree,
                                   kam_bkey_t want, kam_u32 bytes,
                                   kam_bitem_t *out) {
    kam_fs_status_t s = kam_bt_get(fs, tree, want, bytes, out);
    if (s != KAM_FS_MISSING)
        return s;
    if (!out->more || out->next.id != want.id || out->next.type != want.type)
        return KAM_FS_MISSING;
    s = kam_bt_get(fs, tree, out->next, bytes, out);
    return s == KAM_FS_MISSING ? KAM_FS_BROKEN : s;
}

/* ---------------- logical addresses ---------------- */

static int kam_bt_holds(const kam_bchunk_t *c, kam_u64 logical) {
    return c->length != 0 && logical >= c->start &&
           logical - c->start < c->length;
}

/* The superblock lists the chunks with the chunk tree. */
static kam_fs_status_t kam_bt_system_chunk(const kam_btrfs_t *x,
                                           kam_u64 logical,
                                           kam_bchunk_t *out) {
    kam_u32 at = 0;
    while (at + 17 + 80 <= x->system_bytes) {
        const kam_u8 *p = x->system + at;
        kam_bkey_t key = kam_bt_key_at(p);
        kam_fs_status_t s = kam_bt_chunk(out, key.offset, p + 17,
                                         x->system_bytes - at - 17);
        if (s != KAM_FS_OK || key.type != KAM_BTRFS_CHUNK_ITEM)
            return KAM_FS_BROKEN;
        if (kam_bt_holds(out, logical))
            return KAM_FS_OK;
        at += 17 + 48 + out->stripes * 32;
    }
    return KAM_FS_MISSING;
}

static kam_fs_status_t kam_bt_tree_chunk(kam_fs_t *fs, kam_u64 logical,
                                         kam_bchunk_t *out) {
    kam_bkey_t want =
        kam_bt_key(KAM_BTRFS_FIRST, KAM_BTRFS_CHUNK_ITEM, logical);
    kam_bitem_t item;
    kam_fs_status_t s =
        kam_bt_find(fs, &fs->u.btrfs.chunks, &want, &item);
    if (s == KAM_FS_OK && item.key.type == KAM_BTRFS_CHUNK_ITEM)
        s = kam_bt_chunk(out, item.key.offset, item.data, item.bytes);
    else if (s == KAM_FS_OK)
        s = KAM_FS_BROKEN;
    if (s == KAM_FS_OK && !kam_bt_holds(out, logical))
        s = KAM_FS_BROKEN;
    return s == KAM_FS_MISSING ? KAM_FS_BROKEN : s;
}

/* system: only the chunks in the superblock, those of the chunk tree. */
static kam_fs_status_t kam_bt_find_chunk(kam_fs_t *fs, kam_u64 logical,
                                         int system, kam_bchunk_t *out) {
    kam_btrfs_t *x = &fs->u.btrfs;
    kam_fs_status_t s;
    kam_u32 i;
    for (i = 0; i < KAM_BTRFS_CHUNKS; i++) {
        if (kam_bt_holds(&x->chunk[i], logical)) {
            *out = x->chunk[i];
            return KAM_FS_OK;
        }
    }
    s = kam_bt_system_chunk(x, logical, out);
    if (s == KAM_FS_MISSING)
        s = system ? KAM_FS_BROKEN : kam_bt_tree_chunk(fs, logical, out);
    if (s != KAM_FS_OK)
        return s;
    x->chunk[x->next_chunk] = *out;
    x->next_chunk = (x->next_chunk + 1) % KAM_BTRFS_CHUNKS;
    return KAM_FS_OK;
}

/* 1 = this copy of the data is on a disk that missed the last changes. */
static int kam_bt_old_copy(kam_fs_t *fs, kam_u64 logical, kam_u32 copy) {
    kam_bchunk_t c;
    kam_bpiece_t p;
    if (kam_bt_find_chunk(fs, logical, 0, &c) != KAM_FS_OK ||
        copy >= kam_bt_copies(&c))
        return 0;
    kam_bt_place(&c, logical - c.start, copy, &p);
    return kam_bt_stale(&fs->u.btrfs, p.dev);
}

/* File content, from the first copy that can be read. */
static kam_fs_status_t kam_bt_data(kam_fs_t *fs, kam_u64 logical, kam_u8 *dst,
                                   kam_u64 n) {
    kam_fs_status_t s = KAM_FS_BROKEN;
    int old;
    kam_u32 copy;
    for (old = 0; old < 2; old++) {
        for (copy = 0; copy < KAM_BTRFS_STRIPES; copy++) {
            kam_fs_status_t now;
            if (kam_bt_old_copy(fs, logical, copy) != old)
                continue;
            now = kam_bt_read_copy(fs, logical, copy, 0, dst, n);
            if (now == KAM_FS_OK || now == KAM_FS_UNSUPPORTED)
                return now;
            if (now == KAM_FS_MISSING)
                break;
        }
    }
    return s;
}

/* ---------------- subvolumes ---------------- */

/* The tree of a subvolume. */
static kam_fs_status_t kam_bt_subvol(kam_fs_t *fs, kam_u64 id,
                                     const kam_bsubvol_t **out) {
    kam_btrfs_t *x = &fs->u.btrfs;
    kam_bkey_t want = kam_bt_key(id, KAM_BTRFS_ROOT_ITEM, KAM_BTRFS_LAST);
    kam_bitem_t item;
    kam_fs_status_t s;
    *out = &x->subvol;
    if (x->subvol.id == id)
        return KAM_FS_OK;
    x->subvol.id = 0;
    s = kam_bt_find(fs, &x->roots, &want, &item);
    if (s != KAM_FS_OK)
        return s;
    if (item.key.id != id || item.key.type != KAM_BTRFS_ROOT_ITEM)
        return KAM_FS_MISSING;
    if (item.bytes < 239 || item.data[238] >= KAM_BTRFS_LEVELS)
        return KAM_FS_BROKEN;
    x->subvol.tree.generation = kam_le64(item.data + 160);
    x->subvol.dir = kam_le64(item.data + 168);
    x->subvol.tree.at = kam_le64(item.data + 176);
    x->subvol.tree.level = item.data[238];
    x->subvol.tree.system = 0;
    x->subvol.id = id;
    return KAM_FS_OK;
}

/* Go into the subvolume id, which an entry of dir names. Only its real place
 * has a reference: in a snapshot of the parent it is an empty directory. */
static void kam_bt_enter(kam_fs_t *fs, const kam_node_t *dir, kam_u64 id,
                         kam_node_t *out) {
    const kam_bsubvol_t *sub;
    kam_bitem_t item;
    out->flags = KAM_BTRFS_EMPTY;
    out->at = id;
    out->id = 0;
    out->top = 1;
    if (kam_bt_get(fs, &fs->u.btrfs.roots,
                   kam_bt_key(dir->at, KAM_BTRFS_ROOT_REF, id), 18,
                   &item) != KAM_FS_OK ||
        kam_le64(item.data) != dir->id ||
        kam_bt_subvol(fs, id, &sub) != KAM_FS_OK)
        return;
    out->flags = 0;
    out->id = sub->dir;
}

/* ---------------- files ---------------- */

static kam_fs_status_t kam_bt_stat(kam_fs_t *fs, kam_node_t *node) {
    const kam_bsubvol_t *sub;
    kam_bitem_t item;
    kam_fs_status_t s;
    if (node->flags & KAM_BTRFS_EMPTY) {
        node->type = KAM_NODE_DIR;
        node->size = 0;
        return KAM_FS_OK;
    }
    s = kam_bt_subvol(fs, node->at, &sub);
    if (s == KAM_FS_OK)
        s = kam_bt_get(fs, &sub->tree,
                       kam_bt_key(node->id, KAM_BTRFS_INODE_ITEM, 0), 160,
                       &item);
    if (s != KAM_FS_OK)
        return s == KAM_FS_MISSING ? KAM_FS_BROKEN : s;
    node->type = kam_mode_type(kam_le32(item.data + 52));
    node->size = kam_le64(item.data + 16);
    return KAM_FS_OK;
}

/* A part of a file: bytes of it from the offset skip on in what the extent
 * holds. */
typedef struct kam_bextent {
    kam_pack_t pack;
    int is_inline;
    int hole;
    kam_u64 skip;
    kam_u64 bytes;
    kam_u64 plain;   /* size of the whole extent, unpacked */
    kam_u64 logical; /* where it is on the disks, and how large */
    kam_u64 packed;
    const kam_u8 *data; /* inline */
} kam_bextent_t;

static void kam_bt_hole(kam_bextent_t *e, kam_u64 bytes) {
    e->hole = 1;
    e->bytes = bytes ? bytes : 1;
}

/* An extent whose data is in the item. */
static kam_fs_status_t kam_bt_inline(const kam_bitem_t *item,
                                     kam_bextent_t *e) {
    e->data = item->data + KAM_BTRFS_INLINE_AT;
    e->packed = item->bytes - KAM_BTRFS_INLINE_AT;
    e->bytes = e->plain;
    return e->pack || e->plain <= e->packed ? KAM_FS_OK : KAM_FS_BROKEN;
}

/* An extent with a place of its own. */
static kam_fs_status_t kam_bt_regular(const kam_bitem_t *item,
                                      kam_bextent_t *e) {
    const kam_u8 *p = item->data;
    if (item->bytes < KAM_BTRFS_EXTENT_BYTES)
        return KAM_FS_BROKEN;
    e->logical = kam_le64(p + 21);
    e->packed = kam_le64(p + 29);
    e->skip = kam_le64(p + 37);
    e->bytes = kam_le64(p + 45);
    e->hole = p[20] == 2 || e->logical == 0; /* 2 = never written */
    return e->bytes == 0 || e->skip > KAM_BTRFS_LAST - e->bytes
               ? KAM_FS_BROKEN
               : KAM_FS_OK;
}

/* What the item of an extent says about its first byte. */
static kam_fs_status_t kam_bt_extent_item(const kam_bitem_t *item,
                                          kam_bextent_t *e) {
    const kam_u8 *p = item->data;
    if (item->bytes < KAM_BTRFS_INLINE_AT || p[20] > 2)
        return KAM_FS_BROKEN;
    if (p[16] > KAM_PACK_ZSTD || p[17] || kam_le16(p + 18)) /* encrypted */
        return KAM_FS_UNSUPPORTED;
    e->pack = (kam_pack_t)p[16];
    e->plain = kam_le64(p + 8);
    e->is_inline = p[20] == 0;
    e->hole = 0;
    e->skip = 0;
    if (e->is_inline)
        return kam_bt_inline(item, e);
    return kam_bt_regular(item, e);
}

static int kam_bt_is_extent(const kam_bkey_t *k, const kam_node_t *node) {
    return k->id == node->id && k->type == KAM_BTRFS_EXTENT;
}

/* What the file has at the offset at. */
static kam_fs_status_t kam_bt_map(kam_fs_t *fs, const kam_node_t *node,
                                  kam_u64 at, kam_bextent_t *e) {
    kam_bkey_t want = kam_bt_key(node->id, KAM_BTRFS_EXTENT, at);
    const kam_bsubvol_t *sub;
    kam_bitem_t item;
    kam_u64 in;
    kam_fs_status_t s = kam_bt_subvol(fs, node->at, &sub);
    if (s != KAM_FS_OK)
        return s;
    s = kam_bt_find(fs, &sub->tree, &want, &item);
    if (s != KAM_FS_OK && s != KAM_FS_MISSING)
        return s;
    if (s == KAM_FS_OK && kam_bt_is_extent(&item.key, node)) {
        in = at - item.key.offset;
        s = kam_bt_extent_item(&item, e);
        if (s != KAM_FS_OK)
            return s;
        if (in < e->bytes) {
            e->skip += in;
            e->bytes -= in;
            return KAM_FS_OK;
        }
    }
    in = item.more && kam_bt_is_extent(&item.next, node) ? item.next.offset
                                                         : KAM_BTRFS_LAST;
    kam_bt_hole(e, in - at);
    return KAM_FS_OK;
}

/* Unpack the extent to kam_bt_plain, unless it is there already. What the
 * packed data does not fill is zero. */
static kam_fs_status_t kam_bt_unpack(kam_fs_t *fs, const kam_bextent_t *e) {
    kam_fs_status_t s = KAM_FS_OK;
    kam_usize n;
    if (e->packed > KAM_BTRFS_PACKED_MAX || e->plain > KAM_BTRFS_PACKED_MAX)
        return KAM_FS_BROKEN;
    if (!e->is_inline && kam_bt_extent.fs == fs &&
        kam_bt_extent.logical == e->logical)
        return KAM_FS_OK;
    kam_bt_extent.fs = 0;
    if (e->is_inline)
        kam_bt_copy(kam_bt_packed, e->data, e->packed);
    else
        s = kam_bt_data(fs, e->logical, kam_bt_packed, e->packed);
    if (s != KAM_FS_OK)
        return s;
    n = kam_unpack(e->pack, kam_bt_packed, e->packed, kam_bt_plain,
                   KAM_BTRFS_PACKED_MAX, fs->u.btrfs.sector);
    if (n == KAM_UNPACK_FAILED)
        return KAM_FS_BROKEN;
    kam_bt_zero(kam_bt_plain + n, KAM_BTRFS_PACKED_MAX - n);
    if (!e->is_inline) {
        kam_bt_extent.fs = fs;
        kam_bt_extent.logical = e->logical;
    }
    return KAM_FS_OK;
}

static kam_fs_status_t kam_bt_part(kam_fs_t *fs, const kam_bextent_t *e,
                                   kam_u8 *dst, kam_u64 n) {
    kam_fs_status_t s;
    if (e->hole) {
        kam_bt_zero(dst, n);
        return KAM_FS_OK;
    }
    if (e->pack == KAM_PACK_NONE && e->is_inline) {
        kam_bt_copy(dst, e->data + e->skip, n);
        return KAM_FS_OK;
    }
    if (e->pack == KAM_PACK_NONE)
        return kam_bt_data(fs, e->logical + e->skip, dst, n);
    if (e->skip > e->plain || n > e->plain - e->skip)
        return KAM_FS_BROKEN;
    s = kam_bt_unpack(fs, e);
    if (s == KAM_FS_OK)
        kam_bt_copy(dst, kam_bt_plain + e->skip, n);
    return s;
}

static kam_fs_status_t kam_bt_read(kam_fs_t *fs, const kam_node_t *node,
                                   kam_u64 at, kam_u8 *dst, kam_u64 n) {
    while (n > 0) {
        kam_bextent_t e;
        kam_fs_status_t s = kam_bt_map(fs, node, at, &e);
        kam_u64 now;
        if (s != KAM_FS_OK)
            return s;
        now = e.bytes < n ? e.bytes : n;
        s = kam_bt_part(fs, &e, dst, now);
        if (s != KAM_FS_OK)
            return s;
        dst += now;
        at += now;
        n -= now;
    }
    return KAM_FS_OK;
}

/* btrfs never writes in place: the checksum of the data would be wrong, and
 * a snapshot may share it. */
static kam_fs_status_t kam_bt_where(kam_fs_t *fs, const kam_node_t *node,
                                    kam_u64 at, kam_u64 *byte) {
    (void)fs;
    (void)node;
    (void)at;
    (void)byte;
    return KAM_FS_UNSUPPORTED;
}

/* ---------------- directories ---------------- */

/* The name in a directory item. 0 = it does not fit into the item. */
static int kam_bt_name(const kam_bitem_t *item, char *name) {
    kam_u32 n = kam_le16(item->data + 27);
    if (n == 0 || n > 255 || n > item->bytes - 30)
        return 0;
    kam_bt_copy((kam_u8 *)name, item->data + 30, n);
    name[n] = 0;
    return 1;
}

static kam_fs_status_t kam_bt_next_entry(kam_fs_t *fs, const kam_node_t *dir,
                                         kam_u64 *pos, kam_dirent_t *out) {
    const kam_bsubvol_t *sub;
    kam_bitem_t item;
    kam_bkey_t to;
    kam_fs_status_t s;
    if (dir->flags & KAM_BTRFS_EMPTY)
        return KAM_FS_MISSING;
    s = kam_bt_subvol(fs, dir->at, &sub);
    if (s == KAM_FS_OK)
        s = kam_bt_from(fs, &sub->tree,
                        kam_bt_key(dir->id, KAM_BTRFS_DIR_INDEX, *pos), 31,
                        &item);
    if (s != KAM_FS_OK)
        return s;
    if (item.key.offset == KAM_BTRFS_LAST || !kam_bt_name(&item, out->name))
        return KAM_FS_BROKEN;
    *pos = item.key.offset + 1;
    out->alt[0] = 0;
    to = kam_bt_key_at(item.data);
    out->node.flags = 0;
    out->node.top = 0;
    out->node.at = dir->at;
    out->node.id = to.id;
    if (to.type == KAM_BTRFS_ROOT_ITEM)
        kam_bt_enter(fs, dir, to.id, &out->node);
    else if (to.type != KAM_BTRFS_INODE_ITEM)
        return KAM_FS_BROKEN;
    return KAM_FS_OK;
}

/* ---------------- places of Linux systems ---------------- */

/* A path that grows from its end. */
typedef struct kam_bpath {
    char *p;
    kam_usize at; /* the text is from here to the end */
} kam_bpath_t;

static int kam_bt_prepend(kam_bpath_t *t, const kam_u8 *name, kam_u32 n) {
    if (n == 0 || t->at < n + 1u)
        return 0;
    t->at -= n;
    kam_bt_copy((kam_u8 *)t->p + t->at, name, n);
    t->p[--t->at] = '/';
    return 1;
}

/* Put the directories from the root of a subvolume down to dir in front. */
static kam_fs_status_t kam_bt_dir_path(kam_fs_t *fs, kam_u64 subvol,
                                       kam_u64 dir, kam_bpath_t *t) {
    const kam_bsubvol_t *sub;
    kam_fs_status_t s = kam_bt_subvol(fs, subvol, &sub);
    while (s == KAM_FS_OK && dir != sub->dir) {
        kam_bitem_t item;
        s = kam_bt_from(fs, &sub->tree,
                        kam_bt_key(dir, KAM_BTRFS_INODE_REF, 0), 11, &item);
        if (s == KAM_FS_OK && (kam_le16(item.data + 8) > item.bytes - 10 ||
                               !kam_bt_prepend(t, item.data + 10,
                                               kam_le16(item.data + 8))))
            s = KAM_FS_BROKEN;
        else if (s == KAM_FS_OK)
            dir = item.key.offset;
    }
    return s;
}

/* The path of a subvolume from the top of the volume. Every step makes the
 * text longer, so a circle ends too. */
static kam_fs_status_t kam_bt_subvol_path(kam_fs_t *fs, kam_u64 id,
                                          kam_bpath_t *t) {
    while (id != KAM_BTRFS_TOP) {
        kam_bitem_t item;
        kam_u64 dir;
        kam_fs_status_t s =
            kam_bt_from(fs, &fs->u.btrfs.roots,
                        kam_bt_key(id, KAM_BTRFS_ROOT_BACKREF, 0), 19, &item);
        if (s != KAM_FS_OK)
            return s;
        if (kam_le16(item.data + 16) > item.bytes - 18 ||
            !kam_bt_prepend(t, item.data + 18, kam_le16(item.data + 16)))
            return KAM_FS_BROKEN;
        dir = kam_le64(item.data);
        id = item.key.offset;
        s = kam_bt_dir_path(fs, id, dir, t);
        if (s != KAM_FS_OK)
            return s;
    }
    return KAM_FS_OK;
}

/* The subvolume that Linux mounts when nothing names one. */
static kam_u64 kam_bt_default(kam_fs_t *fs) {
    static const kam_u8 name[7] = {'d', 'e', 'f', 'a', 'u', 'l', 't'};
    kam_bitem_t item;
    kam_bkey_t to;
    if (kam_bt_from(fs, &fs->u.btrfs.roots,
                    kam_bt_key(fs->u.btrfs.root_dir, KAM_BTRFS_DIR_ITEM, 0),
                    30 + sizeof(name), &item) != KAM_FS_OK ||
        kam_le16(item.data + 27) != sizeof(name) ||
        !kam_bt_same(item.data + 30, name, sizeof(name)))
        return KAM_BTRFS_TOP;
    to = kam_bt_key_at(item.data);
    return to.type == KAM_BTRFS_ROOT_ITEM ? to.id : KAM_BTRFS_TOP;
}

/* The next subvolume in the top directory that is not the default one. */
static kam_fs_status_t kam_bt_top_subvol(kam_fs_t *fs, kam_u64 *pos,
                                         kam_u64 other) {
    kam_fs_status_t s;
    do {
        s = kam_bt_next_entry(fs, &fs->root, pos, &fs->entry);
    } while (s == KAM_FS_OK && (!fs->entry.node.top || fs->entry.node.flags ||
                                fs->entry.node.at == other));
    return s;
}

static kam_fs_status_t kam_bt_top_path(kam_fs_t *fs, kam_u64 *pos,
                                       kam_u64 other, kam_bpath_t *t) {
    kam_fs_status_t s = kam_bt_top_subvol(fs, pos, other);
    kam_u32 n = 0;
    if (s != KAM_FS_OK)
        return s;
    while (fs->entry.name[n])
        n++;
    return kam_bt_prepend(t, (const kam_u8 *)fs->entry.name, n)
               ? KAM_FS_OK
               : KAM_FS_BROKEN;
}

/* The default subvolume, the top of the volume, then the subvolumes there.
 * Snapshots lie deeper. *pos: 0, 1, then a place in the top directory, where
 * the first index is 2. */
static kam_fs_status_t kam_bt_system(kam_fs_t *fs, kam_u64 *pos, char *path,
                                     kam_usize cap) {
    kam_u64 first = kam_bt_default(fs);
    kam_fs_status_t s = KAM_FS_BROKEN;
    kam_bpath_t t;
    kam_usize i;
    t.p = path;
    t.at = cap - 1;
    path[t.at] = 0;
    if (*pos == 0 && first != KAM_BTRFS_TOP) {
        *pos = 1;
        s = kam_bt_subvol_path(fs, first, &t);
    }
    if (s != KAM_FS_OK) {
        t.at = cap - 1;
        s = KAM_FS_OK;
        if (*pos < 2)
            *pos = 2;
        else
            s = kam_bt_top_path(fs, pos, first, &t);
    }
    for (i = 0; s == KAM_FS_OK && t.at + i < cap; i++)
        path[i] = path[t.at + i];
    return s;
}

/* ---------------- volume ---------------- */

static int kam_bt_power(kam_u32 n, kam_u32 low, kam_u32 high) {
    return n >= low && n <= high && (n & (n - 1)) == 0;
}

static kam_fs_status_t kam_bt_geometry(kam_btrfs_t *x, const kam_u8 *s) {
    if (kam_le64(s + 188) & ~KAM_BTRFS_KNOWN)
        return KAM_FS_UNSUPPORTED;
    x->sector = kam_le32(s + 144);
    x->node = kam_le32(s + 148);
    x->system_bytes = kam_le32(s + 160);
    x->sum = kam_le16(s + 196);
    x->generation = kam_le64(s + 72);
    x->devices = kam_le64(s + 136);
    x->root_dir = kam_le64(s + 128);
    x->roots.at = kam_le64(s + 80);
    x->roots.generation = x->generation;
    x->roots.level = s[198];
    x->chunks.at = kam_le64(s + 88);
    x->chunks.generation = kam_le64(s + 164);
    x->chunks.level = s[199];
    x->chunks.system = 1;
    if (!kam_bt_power(x->sector, 2048, 65536) ||
        !kam_bt_power(x->node, x->sector, 65536) || x->devices == 0 ||
        x->system_bytes > sizeof(x->system) ||
        x->roots.level >= KAM_BTRFS_LEVELS ||
        x->chunks.level >= KAM_BTRFS_LEVELS)
        return KAM_FS_BROKEN;
    kam_bt_copy(x->system, s + 811, x->system_bytes);
    return KAM_FS_OK;
}

/* A volume on several disks shows once, on its first member. The newest
 * superblock counts: a disk may have been away for a while. MISSING = fs is
 * on another member. */
static kam_fs_status_t kam_bt_newest(kam_fs_t *fs, kam_u8 *s) {
    kam_btrfs_t *x = &fs->u.btrfs;
    const kam_btrfs_dev_t *best = 0;
    kam_u32 i;
    for (i = 0; i < kam_bt_dev_count; i++) {
        const kam_btrfs_dev_t *d = &kam_bt_devs[i];
        if (!kam_bt_same(d->fsid, x->fsid, sizeof(x->fsid)))
            continue;
        if (!best && d->id != x->self)
            return KAM_FS_MISSING;
        if (!best || d->generation > best->generation)
            best = d;
    }
    if (!best)
        return KAM_FS_UNSUPPORTED; /* nobody collected the members */
    kam_blk_init(&kam_bt_blk, best->read, best->ctx, best->start,
                 best->sectors);
    kam_bt_blk_of = best;
    return kam_bt_super(&kam_bt_blk, s) ? KAM_FS_OK : KAM_FS_BROKEN;
}

kam_fs_status_t kam_btrfs_mount(kam_fs_t *fs) {
    static const kam_fs_ops_t ops = {kam_bt_next_entry, kam_bt_stat,
                                     kam_bt_read, kam_bt_where,
                                     kam_bt_system};
    kam_btrfs_t *x = &fs->u.btrfs;
    kam_u8 *s = kam_bt_plain;
    const kam_bsubvol_t *sub;
    kam_fs_status_t r = KAM_FS_OK;
    kam_bt_forget();
    if (!kam_bt_super(fs->blk, s))
        return KAM_FS_MISSING;
    x->self = kam_le64(s + 201);
    kam_bt_copy(x->fsid, s + 32, sizeof(x->fsid));
    if (kam_le64(s + 136) > 1)
        r = kam_bt_newest(fs, s);
    if (r == KAM_FS_OK)
        r = kam_bt_geometry(x, s);
    if (r != KAM_FS_OK)
        return r;
    kam_fs_uuid(fs->uuid, s + 32);
    kam_fs_label(fs->label, s + 299, 256);
    fs->ops = &ops;
    fs->type = "btrfs";
    r = kam_bt_subvol(fs, KAM_BTRFS_TOP, &sub);
    fs->root.at = KAM_BTRFS_TOP;
    fs->root.id = sub->dir;
    if (r == KAM_FS_OK)
        r = kam_bt_stat(fs, &fs->root);
    if (r == KAM_FS_OK && fs->root.type != KAM_NODE_DIR)
        r = KAM_FS_BROKEN;
    return r == KAM_FS_MISSING ? KAM_FS_BROKEN : r;
}

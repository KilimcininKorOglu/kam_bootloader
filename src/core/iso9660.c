/* KAM ISO9660 reader (ECMA-119) for the files of an ISO image: names and
 * links of Rock Ridge (SUSP, RRIP 1.12), else the long names of Joliet. */

#include "kam/fs.h"

#define KAM_CD_BLOCK 2048u
#define KAM_CD_FIRST 16u  /* the first volume descriptor */
#define KAM_CD_DESCS 32u  /* of them are looked at */
#define KAM_CD_RECORD 33u /* bytes of a directory record before the name */
#define KAM_CD_HOPS 64u   /* continuation areas of one record */

/* Flags of a directory record. */
#define KAM_CD_DIR 0x02u
#define KAM_CD_ASSOCIATED 0x04u
#define KAM_CD_MORE 0x80u /* the next record has more of the same file */

/* kam_node_t.flags */
#define KAM_CD_REFUSED 1u /* a way to store files that KAM does not read */

/* A directory record, and where it is. */
typedef struct kam_cdrec {
    kam_u8 b[256];
    kam_u64 at;
} kam_cdrec_t;

/* ---------------- system use entries ---------------- */

typedef struct kam_susp {
    kam_fs_t *fs;
    kam_u64 at, end;
    kam_u64 next, next_end; /* the continuation area */
    kam_u32 hops;
    kam_u8 e[256]; /* the entry: signature, length, version, data */
} kam_susp_t;

static void kam_susp_open(kam_susp_t *u, kam_fs_t *fs, const kam_cdrec_t *r,
                          kam_u32 skip) {
    kam_u32 name = r->b[32];
    kam_u32 start = KAM_CD_RECORD + name + (name % 2 == 0) + skip;
    u->fs = fs;
    u->end = r->at + r->b[0];
    u->at = start < r->b[0] ? r->at + start : u->end;
    u->next = u->next_end = 0;
    u->hops = 0;
}

static int kam_susp_is(const kam_susp_t *u, char a, char b, kam_u32 least) {
    return u->e[0] == (kam_u8)a && u->e[1] == (kam_u8)b && u->e[2] >= least;
}

/* Go on in the continuation area. 0 = there is none. */
static int kam_susp_hop(kam_susp_t *u) {
    if (u->next == u->next_end || ++u->hops > KAM_CD_HOPS)
        return 0;
    u->at = u->next;
    u->end = u->next_end;
    u->next = u->next_end = 0;
    return 1;
}

/* Read the entry at u->at. 0 = the area ends here. */
static int kam_susp_entry(kam_susp_t *u) {
    kam_u64 left = u->end - u->at;
    if (left < 4 || kam_blk_read(u->fs->blk, u->at, u->e, 4) ||
        u->e[0] == 0 || u->e[2] < 4 || u->e[2] > left ||
        kam_susp_is(u, 'S', 'T', 4) ||
        kam_blk_read(u->fs->blk, u->at, u->e, u->e[2]))
        return 0;
    u->at += u->e[2];
    return 1;
}

/* The next entry in u->e. 0 = no more. */
static int kam_susp_next(kam_susp_t *u) {
    for (;;) {
        if (!kam_susp_entry(u)) {
            if (!kam_susp_hop(u))
                return 0;
        } else if (kam_susp_is(u, 'C', 'E', 28)) {
            u->next = (kam_u64)kam_le32(u->e + 4) * KAM_CD_BLOCK +
                      kam_le32(u->e + 12);
            u->next_end = u->next + kam_le32(u->e + 20);
        } else {
            return 1;
        }
    }
}

/* ---------------- symbolic links ---------------- */

/* The target is in pieces. dst gets the n bytes from at. */
typedef struct kam_cdlink {
    kam_u8 *dst;
    kam_u64 at, n;
    kam_u64 size; /* so far */
    int joined;   /* no separator before the next piece */
} kam_cdlink_t;

static void kam_link_put(kam_cdlink_t *l, const char *s, kam_u32 n) {
    kam_u32 i;
    for (i = 0; i < n; i++, l->size++) {
        if (l->size >= l->at && l->size - l->at < l->n)
            l->dst[l->size - l->at] = (kam_u8)s[i];
    }
}

/* One component record: flags, length, text. */
static void kam_link_part(kam_cdlink_t *l, const kam_u8 *c) {
    if (l->size > 0 && !l->joined)
        kam_link_put(l, "/", 1);
    l->joined = c[0] & 1;
    if (c[0] & 2) {
        kam_link_put(l, ".", 1);
    } else if (c[0] & 4) {
        kam_link_put(l, "..", 2);
    } else if (c[0] & 8) {
        kam_link_put(l, "/", 1);
        l->joined = 1; /* no other separator */
    } else {
        kam_link_put(l, (const char *)c + 2, c[1]);
    }
}

static void kam_link_entry(kam_cdlink_t *l, const kam_u8 *e) {
    kam_u32 at = 5;
    while (at + 2 <= e[2] && at + 2u + e[at + 1] <= e[2]) {
        kam_link_part(l, e + at);
        at += 2u + e[at + 1];
    }
}

/* ---------------- directory records ---------------- */

static int kam_cd_record(kam_fs_t *fs, kam_u64 at, kam_cdrec_t *r) {
    r->at = at;
    return kam_blk_read(fs->blk, at, r->b, 1) == 0 &&
           r->b[0] > KAM_CD_RECORD &&
           kam_blk_read(fs->blk, at, r->b, r->b[0]) == 0 &&
           KAM_CD_RECORD + r->b[32] <= r->b[0];
}

/* The record at *pos of a directory or behind it. A record does not go over
 * the end of a block, the rest of the block is zeros. */
static kam_fs_status_t kam_cd_step(kam_fs_t *fs, const kam_node_t *dir,
                                   kam_u64 *pos, kam_cdrec_t *r) {
    while (*pos < dir->size) {
        kam_u8 n;
        if (kam_blk_read(fs->blk, dir->at + *pos, &n, 1))
            return KAM_FS_BROKEN;
        if (n != 0) {
            if (!kam_cd_record(fs, dir->at + *pos, r))
                return KAM_FS_BROKEN;
            *pos += n;
            return KAM_FS_OK;
        }
        *pos = (*pos / KAM_CD_BLOCK + 1) * KAM_CD_BLOCK;
    }
    return KAM_FS_MISSING;
}

static void kam_cd_node(const kam_cdrec_t *r, kam_node_t *n) {
    const kam_u8 *b = r->b;
    n->type = b[25] & KAM_CD_DIR ? KAM_NODE_DIR : KAM_NODE_FILE;
    n->flags = b[26] || b[27] ? KAM_CD_REFUSED : 0; /* interleaved */
    n->id = r->at;
    n->at = ((kam_u64)kam_le32(b + 2) + b[1]) * KAM_CD_BLOCK;
    n->size = kam_le32(b + 10);
    n->top = 0;
}

/* A file above 4GB has several records. KAM reads it when the parts lie one
 * after another, as every tool writes them. */
static kam_fs_status_t kam_cd_more(kam_fs_t *fs, const kam_node_t *dir,
                                   kam_u64 *pos, kam_cdrec_t *r,
                                   kam_node_t *n) {
    while (r->b[25] & KAM_CD_MORE) {
        kam_node_t part;
        kam_fs_status_t s = kam_cd_step(fs, dir, pos, r);
        if (s != KAM_FS_OK)
            return KAM_FS_BROKEN;
        kam_cd_node(r, &part);
        if (part.at != n->at + n->size)
            n->flags |= KAM_CD_REFUSED;
        n->size += part.size;
    }
    return KAM_FS_OK;
}

/* ---------------- names ---------------- */

/* The version ";1" and the dot of a name without extension go away. */
static kam_u32 kam_cd_bare(const kam_u8 *name, kam_u32 n, kam_u32 unit) {
    if (n > 2 * unit && name[(n / unit - 2) * unit + unit - 1] == ';')
        n -= 2 * unit;
    if (n > unit && name[n - 1] == '.')
        n -= unit;
    return n;
}

static int kam_cd_joliet(const kam_u8 *name, kam_u32 n, char *out) {
    kam_char16 wide[128];
    kam_u32 i;
    for (i = 0; i < n / 2; i++)
        wide[i] = (kam_char16)kam_be16(name + 2 * i);
    wide[i] = 0;
    return kam_utf8(out, KAM_NAME_BYTES, wide);
}

/* The name in the record itself. */
static int kam_cd_name(const kam_fs_t *fs, const kam_cdrec_t *r, char *out) {
    kam_u32 unit = fs->u.cd.joliet ? 2 : 1, i;
    kam_u32 n = kam_cd_bare(r->b + KAM_CD_RECORD, r->b[32], unit);
    if (fs->u.cd.joliet)
        return kam_cd_joliet(r->b + KAM_CD_RECORD, n, out);
    for (i = 0; i < n; i++)
        out[i] = (char)r->b[KAM_CD_RECORD + i];
    out[n] = 0;
    return 1;
}

/* Append a piece of a Rock Ridge name. 0 = too long. */
static int kam_cd_nm(const kam_u8 *e, char *out, kam_usize *n) {
    kam_u32 i;
    if (*n + e[2] >= KAM_NAME_BYTES)
        return 0;
    for (i = 5; i < e[2]; i++)
        out[(*n)++] = (char)e[i];
    out[*n] = 0;
    return 1;
}

/* An entry about the file itself. */
static void kam_cd_mode(const kam_susp_t *u, kam_node_t *n) {
    if (kam_susp_is(u, 'P', 'X', 8) && n->type != KAM_NODE_DIR)
        n->type = kam_mode_type(kam_le32(u->e + 4));
    else if (kam_susp_is(u, 'Z', 'F', 4) || kam_susp_is(u, 'S', 'F', 4))
        n->flags |= KAM_CD_REFUSED; /* packed, sparse */
    else if (kam_susp_is(u, 'C', 'L', 4)) /* a directory elsewhere */
        n->type = KAM_NODE_OTHER;
}

/* What Rock Ridge says about a file. */
static int kam_cd_rock(kam_fs_t *fs, const kam_cdrec_t *r,
                       kam_dirent_t *out) {
    kam_susp_t u;
    kam_cdlink_t l = {0, 0, 0, 0, 0};
    kam_usize n = 0;
    int ok = 1;
    kam_susp_open(&u, fs, r, fs->u.cd.skip);
    while (ok && kam_susp_next(&u)) {
        if (kam_susp_is(&u, 'N', 'M', 5))
            ok = kam_cd_nm(u.e, out->name, &n);
        else if (kam_susp_is(&u, 'S', 'L', 5))
            kam_link_entry(&l, u.e);
        else
            kam_cd_mode(&u, &out->node);
    }
    if (out->node.type == KAM_NODE_LINK)
        out->node.size = l.size;
    return ok;
}

/* ---------------- file system ---------------- */

/* "." and ".." have the names 0 and 1. */
static int kam_cd_dots(const kam_cdrec_t *r) {
    return r->b[32] == 1 && r->b[KAM_CD_RECORD] <= 1;
}

static kam_fs_status_t kam_cd_next(kam_fs_t *fs, const kam_node_t *dir,
                                   kam_u64 *pos, kam_dirent_t *out) {
    kam_cdrec_t r, last;
    kam_fs_status_t s;
    do {
        s = kam_cd_step(fs, dir, pos, &r);
        if (s != KAM_FS_OK)
            return s;
    } while (kam_cd_dots(&r) || (r.b[25] & KAM_CD_ASSOCIATED));
    out->alt[0] = 0;
    kam_cd_node(&r, &out->node);
    if (!kam_cd_name(fs, &r, out->name) ||
        (fs->u.cd.rock && !kam_cd_rock(fs, &r, out)))
        return KAM_FS_BROKEN;
    last = r;
    return kam_cd_more(fs, dir, pos, &last, &out->node);
}

static kam_fs_status_t kam_cd_stat(kam_fs_t *fs, kam_node_t *node) {
    (void)fs;
    (void)node;
    return KAM_FS_OK;
}

static kam_fs_status_t kam_cd_read(kam_fs_t *fs, const kam_node_t *node,
                                   kam_u64 at, kam_u8 *dst, kam_u64 n) {
    kam_cdlink_t l = {dst, at, n, 0, 0};
    kam_susp_t u;
    kam_cdrec_t r;
    if (node->flags & KAM_CD_REFUSED)
        return KAM_FS_UNSUPPORTED;
    if (node->type != KAM_NODE_LINK)
        return kam_blk_read(fs->blk, node->at + at, dst, n) ? KAM_FS_BROKEN
                                                            : KAM_FS_OK;
    if (!kam_cd_record(fs, node->id, &r))
        return KAM_FS_BROKEN;
    kam_susp_open(&u, fs, &r, fs->u.cd.skip);
    while (kam_susp_next(&u)) {
        if (kam_susp_is(&u, 'S', 'L', 5))
            kam_link_entry(&l, u.e);
    }
    return l.size == node->size ? KAM_FS_OK : KAM_FS_BROKEN;
}

/* An ISO image is never written. */
static kam_fs_status_t kam_cd_where(kam_fs_t *fs, const kam_node_t *node,
                                    kam_u64 at, kam_u64 *byte) {
    (void)fs;
    (void)node;
    (void)at;
    (void)byte;
    return KAM_FS_UNSUPPORTED;
}

/* The first record of the root directory tells that the disc has system use
 * entries, and how many bytes of each area belong to something else. */
static void kam_cd_find_rock(kam_fs_t *fs) {
    kam_cdrec_t r;
    kam_susp_t u;
    if (!kam_cd_record(fs, fs->root.at, &r))
        return;
    kam_susp_open(&u, fs, &r, 0);
    if (kam_susp_entry(&u) && kam_susp_is(&u, 'S', 'P', 7) &&
        u.e[4] == 0xBE && u.e[5] == 0xEF) {
        fs->u.cd.rock = 1;
        fs->u.cd.skip = u.e[6];
    }
}

static int kam_cd_is_joliet(const kam_u8 *d) {
    return d[0] == 2 && d[88] == '%' && d[89] == '/' &&
           (d[90] == '@' || d[90] == 'C' || d[90] == 'E');
}

/* Take the root directory of a volume descriptor. */
static void kam_cd_root(kam_fs_t *fs, const kam_u8 *d) {
    kam_cdrec_t r;
    kam_u32 i;
    for (i = 0; i <= KAM_CD_RECORD; i++)
        r.b[i] = d[156 + i];
    r.at = 0;
    kam_cd_node(&r, &fs->root);
    fs->root.type = KAM_NODE_DIR;
    fs->root.top = 1;
}

/* Joliet counts only for a disc without Rock Ridge. */
static kam_fs_status_t kam_cd_descriptors(kam_fs_t *fs, kam_u8 *d) {
    kam_u32 i;
    for (i = 1; i < KAM_CD_DESCS && !fs->u.cd.rock; i++) {
        if (kam_blk_read(fs->blk, (KAM_CD_FIRST + i) * KAM_CD_BLOCK, d, 256))
            return KAM_FS_BROKEN;
        if (d[0] == 255)
            break;
        if (kam_cd_is_joliet(d)) {
            fs->u.cd.joliet = 1;
            kam_cd_root(fs, d);
            break;
        }
    }
    return KAM_FS_OK;
}

kam_fs_status_t kam_iso9660_mount(kam_fs_t *fs, kam_blk_t *b) {
    static const kam_fs_ops_t ops = {kam_cd_next, kam_cd_stat, kam_cd_read,
                                     kam_cd_where, 0};
    static const char magic[] = "\1CD001\1";
    kam_u8 d[256];
    kam_usize i;
    for (i = 0; i < sizeof(*fs); i++)
        ((kam_u8 *)fs)[i] = 0;
    fs->blk = b;
    if (kam_blk_read(b, KAM_CD_FIRST * KAM_CD_BLOCK, d, sizeof(d)))
        return KAM_FS_MISSING;
    for (i = 0; i < sizeof(magic) - 1; i++) {
        if (d[i] != (kam_u8)magic[i])
            return KAM_FS_MISSING;
    }
    if (kam_le16(d + 128) != KAM_CD_BLOCK)
        return KAM_FS_UNSUPPORTED;
    fs->ops = &ops;
    fs->type = "iso9660";
    kam_fs_label(fs->label, d + 40, 32);
    kam_cd_root(fs, d);
    kam_cd_find_rock(fs);
    fs->fold = !fs->u.cd.rock; /* the other names have no real case */
    return kam_cd_descriptors(fs, d);
}

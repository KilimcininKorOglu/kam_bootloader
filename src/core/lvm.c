/* KAM logical volumes: the text format of LVM2, which is on every physical
 * volume of a group. */

#include "kam/lvm.h"

#define KAM_LVM_LABELS 4u /* sectors that may have the label */
#define KAM_LVM_RING 512u /* the text goes round behind the area header */
#define KAM_LVM_TEXT_MAX (4u << 20)
#define KAM_LVM_NAME 129u
#define KAM_LVM_NONE 0xFFFFFFFFu
#define KAM_LVM_EXTENTS (1ull << 32)
#define KAM_LVM_SECTORS (1ull << 48) /* more than any disk has */
#define KAM_LVS_MAX 256u /* in a group */

static int kam_text_is(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int kam_same_bytes(const void *a, const void *b, kam_usize n) {
    const kam_u8 *x = (const kam_u8 *)a, *y = (const kam_u8 *)b;
    kam_usize i;
    for (i = 0; i < n; i++) {
        if (x[i] != y[i])
            return 0;
    }
    return 1;
}

kam_u32 kam_lvm_crc(kam_u32 crc, const kam_u8 *p, kam_usize n) {
    kam_usize i;
    int bit;
    for (i = 0; i < n; i++) {
        crc ^= p[i];
        for (bit = 0; bit < 8; bit++)
            crc = crc & 1 ? crc >> 1 ^ 0xEDB88320u : crc >> 1;
    }
    return crc;
}

/* ---------------- text ---------------- */

/* The text of a group, character by character. */
typedef struct kam_text {
    kam_blk_t *blk;
    const kam_pv_t *pv;
    kam_u64 at; /* in the area */
    kam_u64 left;
    int held; /* the character that the last token did not take */
    int bad;
    int in_list;
    kam_u32 index;
} kam_text_t;

static void kam_text_open(kam_text_t *t, kam_blk_t *work, const kam_pv_t *pv) {
    kam_blk_init(work, pv->read, pv->ctx, pv->start, pv->count);
    t->blk = work;
    t->pv = pv;
    t->at = pv->text;
    t->left = pv->text_bytes;
    t->held = -1;
    t->bad = 0;
    t->in_list = 0;
    t->index = 0;
}

/* 0 = the end, or a read error. */
static int kam_text_char(kam_text_t *t) {
    kam_u8 c = 0;
    if (t->held >= 0) {
        c = (kam_u8)t->held;
        t->held = -1;
        return c;
    }
    if (t->left == 0)
        return 0;
    if (kam_blk_read(t->blk, t->pv->area + t->at, &c, 1)) {
        t->bad = 1;
        t->left = 0;
        return 0;
    }
    t->left--;
    if (++t->at == t->pv->area_bytes)
        t->at = KAM_LVM_RING;
    return c;
}

/* The checksum over the whole text. */
static int kam_text_ok(kam_text_t *t, kam_u32 want) {
    kam_u32 crc = KAM_LVM_CRC_START;
    while (t->left > 0) {
        kam_u8 c = (kam_u8)kam_text_char(t);
        crc = kam_lvm_crc(crc, &c, 1);
    }
    return !t->bad && crc == want;
}

static int kam_is_space(int c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ',';
}

static int kam_is_mark(int c) {
    return c == '{' || c == '}' || c == '[' || c == ']' || c == '=' ||
           c == '#' || c == '"';
}

/* The first character that is no space and in no comment. */
static int kam_text_skip(kam_text_t *t) {
    int c = kam_text_char(t);
    while (kam_is_space(c) || c == '#') {
        if (c == '#') {
            while (c != 0 && c != '\n')
                c = kam_text_char(t);
        } else {
            c = kam_text_char(t);
        }
    }
    return c;
}

/* Too long a text is cut: no name that counts here is as long. */
static void kam_put(char *out, kam_usize *n, int c) {
    if (*n + 1 < KAM_LVM_NAME)
        out[(*n)++] = (char)c;
}

/* Up to the closing quote. */
static void kam_string(kam_text_t *t, char *out, kam_usize *n) {
    int c = kam_text_char(t);
    while (c != 0 && c != '"') {
        if (c == '\\')
            c = kam_text_char(t);
        kam_put(out, n, c);
        c = kam_text_char(t);
    }
}

/* A mark comes back as it is, a word or a string as 'w' with its text in
 * out, the end as 0. */
static int kam_token(kam_text_t *t, char *out) {
    int c = kam_text_skip(t);
    kam_usize n = 0;
    if (c == '"') {
        kam_string(t, out, &n);
        out[n] = 0;
        return 'w';
    }
    out[0] = 0;
    if (c == 0 || kam_is_mark(c))
        return c;
    while (c != 0 && !kam_is_space(c) && !kam_is_mark(c)) {
        kam_put(out, &n, c);
        c = kam_text_char(t);
    }
    if (c != 0)
        t->held = c;
    out[n] = 0;
    return 'w';
}

typedef enum kam_lvm_kind {
    KAM_LVM_END,
    KAM_LVM_OPEN,  /* key { */
    KAM_LVM_CLOSE, /* } */
    KAM_LVM_VALUE  /* key = text, or one item of a list */
} kam_lvm_kind_t;

typedef struct kam_lvm_item {
    kam_lvm_kind_t kind;
    kam_u32 index; /* in a list */
    char key[KAM_LVM_NAME];
    char text[KAM_LVM_NAME];
} kam_lvm_item_t;

static kam_lvm_kind_t kam_text_fail(kam_text_t *t) {
    t->bad = 1;
    return KAM_LVM_END;
}

/* What stands behind a key. END = a list begins. */
static kam_lvm_kind_t kam_after_key(kam_text_t *t, kam_lvm_item_t *it) {
    int c = kam_token(t, it->text);
    if (c == '{')
        return KAM_LVM_OPEN;
    if (c != '=')
        return kam_text_fail(t);
    c = kam_token(t, it->text);
    if (c == '[') {
        t->in_list = 1;
        t->index = 0;
        return KAM_LVM_END;
    }
    return c == 'w' ? KAM_LVM_VALUE : kam_text_fail(t);
}

static kam_lvm_kind_t kam_text_next(kam_text_t *t, kam_lvm_item_t *it) {
    for (;;) {
        int c;
        if (!t->in_list) {
            c = kam_token(t, it->key);
            it->index = 0;
            if (c != 'w')
                return c == '}' ? KAM_LVM_CLOSE
                                : (c ? kam_text_fail(t) : KAM_LVM_END);
            it->kind = kam_after_key(t, it);
            if (it->kind != KAM_LVM_END || t->bad)
                return it->kind;
        }
        c = kam_token(t, it->text);
        if (c == 'w') {
            it->index = t->index++;
            return KAM_LVM_VALUE;
        }
        if (c != ']')
            return kam_text_fail(t);
        t->in_list = 0;
    }
}

/* All ones = no number. */
static kam_u64 kam_number(const char *s) {
    kam_u64 n = 0;
    if (!*s)
        return ~(kam_u64)0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || n > (~(kam_u64)0 >> 5))
            return ~(kam_u64)0;
        n = n * 10 + (kam_u64)(*s - '0');
    }
    return n;
}

/* The text has a '-' between groups of characters, the label does not. */
static void kam_id(char *dst, const char *text) {
    kam_usize n = 0;
    for (; *text && n < KAM_LVM_ID; text++) {
        if (*text != '-')
            dst[n++] = *text;
    }
    while (n < KAM_LVM_ID)
        dst[n++] = 0;
}

/* ---------------- physical volume ---------------- */

/* The group and the age of the text. */
static int kam_pv_group(kam_pv_t *pv, kam_text_t *t) {
    kam_lvm_item_t it;
    kam_u32 depth = 0, seen = 0;
    while (seen != 3) {
        kam_lvm_kind_t kind = kam_text_next(t, &it);
        if (kind == KAM_LVM_END || kind == KAM_LVM_CLOSE)
            return 0;
        if (kind == KAM_LVM_OPEN && ++depth > 1)
            return 0; /* both stand before every section */
        if (depth != 1 || kind != KAM_LVM_VALUE)
            continue;
        if (kam_text_is(it.key, "id")) {
            kam_id(pv->group, it.text);
            seen |= 1;
        } else if (kam_text_is(it.key, "seqno")) {
            pv->seqno = kam_number(it.text);
            seen |= 2;
        }
    }
    return 1;
}

/* The header of a metadata area. 1 = it names a text inside of the area. */
static int kam_area_head(kam_pv_t *pv, const kam_u8 *h, kam_u64 bytes) {
    static const char magic[] = " LVM2 x[5A%r0N*>";
    if (!kam_same_bytes(h + 4, magic, 16) || kam_le32(h + 20) != 1 ||
        kam_lvm_crc(KAM_LVM_CRC_START, h + 4, KAM_SECTOR - 4) != kam_le32(h))
        return 0;
    pv->area_bytes = kam_le64(h + 32);
    pv->text = kam_le64(h + 40);
    pv->text_bytes = kam_le64(h + 48);
    if (pv->area_bytes != bytes || pv->text < KAM_LVM_RING ||
        pv->text >= bytes)
        return 0;
    return pv->text_bytes != 0 && pv->text_bytes <= bytes - KAM_LVM_RING &&
           pv->text_bytes <= KAM_LVM_TEXT_MAX &&
           !(kam_le32(h + 60) & 1); /* bit 0: ignore it */
}

/* One metadata area. 1 = it has a text that is complete. */
static int kam_pv_area(kam_pv_t *pv, kam_blk_t *b, kam_u64 at,
                       kam_u64 bytes) {
    kam_u8 h[KAM_SECTOR];
    kam_text_t t;
    if (bytes <= KAM_LVM_RING || at > b->bytes || bytes > b->bytes - at ||
        kam_blk_read(b, at, h, sizeof(h)) || !kam_area_head(pv, h, bytes))
        return 0;
    pv->area = at;
    kam_text_open(&t, b, pv);
    if (kam_text_ok(&t, kam_le32(h + 56))) {
        kam_text_open(&t, b, pv);
        if (kam_pv_group(pv, &t))
            return 1;
    }
    pv->area = 0;
    return 0;
}

/* Behind the header: data areas, an empty one, metadata areas, an empty
 * one. */
static void kam_pv_areas(kam_pv_t *pv, kam_blk_t *b, kam_u64 at,
                         kam_u64 end) {
    kam_u32 lists = 0;
    for (; lists < 2 && at + 16 <= end; at += 16) {
        kam_u8 a[16];
        kam_u64 where;
        if (kam_blk_read(b, at, a, sizeof(a)))
            return;
        where = kam_le64(a);
        if (where == 0)
            lists++;
        else if (lists == 1 && kam_pv_area(pv, b, where, kam_le64(a + 8)))
            return;
    }
}

static int kam_pv_label(kam_pv_t *pv, kam_blk_t *b, kam_u32 sector) {
    kam_u8 h[KAM_SECTOR];
    kam_u32 at, i;
    if (kam_blk_read(b, sector * KAM_SECTOR, h, sizeof(h)) ||
        !kam_same_bytes(h, "LABELONE", 8) ||
        !kam_same_bytes(h + 24, "LVM2 001", 8) || kam_le64(h + 8) != sector)
        return 0;
    at = kam_le32(h + 20);
    if (at < 32 || at > KAM_SECTOR - 40 ||
        kam_lvm_crc(KAM_LVM_CRC_START, h + 20, sizeof(h) - 20) !=
            kam_le32(h + 16))
        return 0;
    for (i = 0; i < KAM_LVM_ID; i++)
        pv->id[i] = (char)h[at + i];
    kam_pv_areas(pv, b, (kam_u64)sector * KAM_SECTOR + at + 40,
                 ((kam_u64)sector + 1) * KAM_SECTOR);
    return 1;
}

int kam_pv_add(kam_pvs_t *pvs, kam_blk_t *b) {
    kam_pv_t *pv = &pvs->pv[pvs->count];
    kam_u32 i;
    if (pvs->count == KAM_PVS_MAX)
        return 0;
    pv->read = b->read;
    pv->place = b->place;
    pv->ctx = b->ctx;
    pv->start = b->start;
    pv->count = b->bytes / KAM_SECTOR;
    pv->area = 0;
    pv->seqno = 0;
    kam_id(pv->group, "");
    for (i = 0; i < KAM_LVM_LABELS; i++) {
        if (kam_pv_label(pv, b, i)) {
            pvs->count++;
            return 1;
        }
    }
    return 0;
}

/* ---------------- logical volume ---------------- */

typedef struct kam_lvm_disk {
    char name[KAM_LVM_NAME]; /* in the text */
    kam_u32 pv;              /* in the list, KAM_LVM_NONE = not there */
    kam_u64 start;           /* sector of the first extent */
} kam_lvm_disk_t;

typedef enum kam_lvm_area {
    KAM_LVM_OTHER,
    KAM_LVM_PVS,
    KAM_LVM_LVS
} kam_lvm_area_t;

typedef struct kam_lvm_walk {
    const kam_pvs_t *pvs;
    kam_lv_t *lv;
    kam_u32 wanted; /* number of the logical volume */
    kam_u32 lvs;    /* started so far */
    kam_u32 depth;  /* open sections, 1 = the group */
    kam_lvm_area_t area;
    kam_u64 extent; /* sectors */
    kam_u32 disks;
    kam_lvm_disk_t disk[KAM_PVS_MAX];
    int visible;
    int skip; /* something in the volume is not for this reader */
    int striped;
} kam_lvm_walk_t;

/* The volume that the caller wants is open. */
static int kam_is_wanted(const kam_lvm_walk_t *w) {
    return w->area == KAM_LVM_LVS && w->lvs == w->wanted + 1;
}

static kam_lvm_disk_t *kam_last_disk(kam_lvm_walk_t *w) {
    return w->disks > 0 && w->disks <= KAM_PVS_MAX ? &w->disk[w->disks - 1]
                                                   : 0;
}

static void kam_open_disk(kam_lvm_walk_t *w, const char *name) {
    kam_lvm_disk_t *d;
    kam_usize i = 0;
    if (w->disks > KAM_PVS_MAX) /* one more than the table has: full */
        return;
    w->disks++;
    d = kam_last_disk(w);
    if (!d)
        return;
    do {
        d->name[i] = name[i];
    } while (name[i++]);
    d->pv = KAM_LVM_NONE;
    d->start = 0;
}

static void kam_open_seg(kam_lvm_walk_t *w) {
    kam_lv_seg_t *s;
    if (w->lv->segs == KAM_LV_SEGS) {
        w->skip = 1;
        return;
    }
    s = &w->lv->seg[w->lv->segs++];
    s->start = ~(kam_u64)0;
    s->count = 0;
    s->stripes = 0;
    s->stripe_size = 0;
    w->striped = 0;
}

static void kam_lvm_open(kam_lvm_walk_t *w, const char *key) {
    w->depth++;
    if (w->depth == 2) {
        w->area = kam_text_is(key, "physical_volumes")  ? KAM_LVM_PVS
                  : kam_text_is(key, "logical_volumes") ? KAM_LVM_LVS
                                                        : KAM_LVM_OTHER;
    } else if (w->depth == 3 && w->area == KAM_LVM_PVS) {
        kam_open_disk(w, key);
    } else if (w->depth == 3 && w->area == KAM_LVM_LVS) {
        w->lvs++;
    } else if (w->depth == 4 && kam_is_wanted(w)) {
        kam_open_seg(w);
    }
}

static void kam_disk_value(kam_lvm_walk_t *w, const kam_lvm_item_t *it) {
    kam_lvm_disk_t *d = kam_last_disk(w);
    char id[KAM_LVM_ID];
    kam_u32 i;
    if (!d)
        return;
    if (kam_text_is(it->key, "pe_start"))
        d->start = kam_number(it->text);
    if (!kam_text_is(it->key, "id"))
        return;
    kam_id(id, it->text);
    for (i = 0; i < w->pvs->count; i++) {
        if (kam_same_bytes(id, w->pvs->pv[i].id, KAM_LVM_ID))
            d->pv = i;
    }
}

/* Extents in sectors. Too large a number becomes a volume that is left
 * out. */
static kam_u64 kam_extents(kam_lvm_walk_t *w, const char *text) {
    kam_u64 n = kam_number(text);
    if (n < KAM_LVM_EXTENTS && n * w->extent < KAM_LVM_SECTORS)
        return n * w->extent;
    w->skip = 1;
    return 0;
}

/* stripes = [ "pv0", 0, "pv1", 0 ]: a disk, then its first extent. */
static void kam_stripe(kam_lvm_walk_t *w, kam_lv_seg_t *s,
                       const kam_lvm_item_t *it) {
    kam_u32 n = it->index / 2, i;
    if (n >= KAM_LV_STRIPES) {
        w->skip = 1;
        return;
    }
    if (it->index % 2 == 0) {
        s->pv[n] = KAM_LVM_NONE;
        for (i = 0; i < w->disks && i < KAM_PVS_MAX; i++) {
            if (kam_text_is(w->disk[i].name, it->text)) {
                s->pv[n] = w->disk[i].pv;
                s->at[n] = w->disk[i].start;
            }
        }
        return;
    }
    if (s->pv[n] == KAM_LVM_NONE || s->at[n] >= KAM_LVM_SECTORS) {
        w->skip = 1;
        return;
    }
    s->at[n] += kam_extents(w, it->text);
    s->stripes = n + 1;
}

static void kam_seg_value(kam_lvm_walk_t *w, const kam_lvm_item_t *it) {
    kam_lv_seg_t *s;
    if (w->lv->segs == 0 || w->skip)
        return;
    s = &w->lv->seg[w->lv->segs - 1];
    if (kam_text_is(it->key, "start_extent"))
        s->start = kam_extents(w, it->text);
    else if (kam_text_is(it->key, "extent_count"))
        s->count = kam_extents(w, it->text);
    else if (kam_text_is(it->key, "stripe_size"))
        s->stripe_size = kam_number(it->text);
    else if (kam_text_is(it->key, "type"))
        w->striped = kam_text_is(it->text, "striped");
    else if (kam_text_is(it->key, "stripes"))
        kam_stripe(w, s, it);
}

static void kam_lv_value(kam_lvm_walk_t *w, const kam_lvm_item_t *it) {
    if (kam_text_is(it->key, "id"))
        kam_id(w->lv->id, it->text);
    else if (kam_text_is(it->key, "status") && kam_text_is(it->text, "VISIBLE"))
        w->visible = 1;
}

static void kam_lvm_value(kam_lvm_walk_t *w, const kam_lvm_item_t *it) {
    if (w->depth == 1 && kam_text_is(it->key, "extent_size")) {
        w->extent = kam_number(it->text);
        if (w->extent >= KAM_LVM_EXTENTS)
            w->extent = 0;
    } else if (w->depth == 3 && w->area == KAM_LVM_PVS) {
        kam_disk_value(w, it);
    } else if (w->depth == 3 && kam_is_wanted(w)) {
        kam_lv_value(w, it);
    } else if (w->depth == 4 && kam_is_wanted(w)) {
        kam_seg_value(w, it);
    }
}

/* Each segment goes on where the last one ended. */
static int kam_seg_ok(const kam_lvm_walk_t *w, const kam_lv_seg_t *s) {
    if (!w->striped || s->stripes == 0 || s->count == 0 ||
        s->start != w->lv->sectors)
        return 0;
    return s->stripes == 1 ||
           (s->stripe_size != 0 && s->stripe_size <= s->count);
}

/* The segment is complete. */
static void kam_close_seg(kam_lvm_walk_t *w) {
    const kam_lv_seg_t *s;
    if (w->skip || w->lv->segs == 0)
        return;
    s = &w->lv->seg[w->lv->segs - 1];
    if (!kam_seg_ok(w, s) || w->lv->sectors + s->count >= KAM_LVM_SECTORS) {
        w->skip = 1;
        return;
    }
    w->lv->sectors += s->count;
}

/* 1 = that was the end of the volume the caller wants. */
static int kam_lvm_close(kam_lvm_walk_t *w) {
    if (w->depth == 4 && kam_is_wanted(w))
        kam_close_seg(w);
    if (w->depth == 3 && kam_is_wanted(w))
        return 1;
    if (w->depth > 0)
        w->depth--;
    return 0;
}

/* Another physical volume has a newer text of the group, or the same text
 * and comes first. */
static int kam_has_better(const kam_pvs_t *pvs, kam_u32 pv) {
    const kam_pv_t *own = &pvs->pv[pv];
    kam_u32 i;
    for (i = 0; i < pvs->count; i++) {
        const kam_pv_t *p = &pvs->pv[i];
        if (i != pv && p->area &&
            kam_same_bytes(p->group, own->group, KAM_LVM_ID) &&
            (p->seqno > own->seqno || (p->seqno == own->seqno && i < pv)))
            return 1;
    }
    return 0;
}

static kam_lv_status_t kam_lvm_result(const kam_lvm_walk_t *w) {
    return w->visible && !w->skip && w->extent != 0 && w->lv->segs > 0
               ? KAM_LV_OK
               : KAM_LV_SKIP;
}

kam_lv_status_t kam_lv_get(const kam_pvs_t *pvs, kam_u32 pv, kam_u32 number,
                           kam_blk_t *work, kam_lv_t *out) {
    kam_lvm_walk_t w;
    kam_lvm_item_t it;
    kam_text_t t;
    if (pv >= pvs->count || number >= KAM_LVS_MAX || !pvs->pv[pv].area ||
        kam_has_better(pvs, pv))
        return KAM_LV_END;
    w.pvs = pvs;
    w.lv = out;
    w.wanted = number;
    w.lvs = w.depth = w.disks = 0;
    w.area = KAM_LVM_OTHER;
    w.extent = 0;
    w.visible = w.skip = w.striped = 0;
    out->pvs = pvs;
    out->sectors = 0;
    out->segs = 0;
    kam_id(out->id, "");
    kam_text_open(&t, work, &pvs->pv[pv]);
    for (;;) {
        switch (kam_text_next(&t, &it)) {
        case KAM_LVM_OPEN:
            kam_lvm_open(&w, it.key);
            break;
        case KAM_LVM_VALUE:
            kam_lvm_value(&w, &it);
            break;
        case KAM_LVM_CLOSE:
            if (kam_lvm_close(&w))
                return kam_lvm_result(&w);
            break;
        default:
            return KAM_LV_END;
        }
    }
}

/* ---------------- reading ---------------- */

/* Where a sector of the logical volume is, and how many follow it there.
 * 0 = nowhere. */
static const kam_pv_t *kam_lv_find(const kam_lv_t *lv, kam_u64 lba,
                                   kam_u64 *at, kam_u64 *count) {
    const kam_lv_seg_t *s = lv->seg;
    const kam_pv_t *pv;
    kam_u64 in, stripe = 0;
    kam_u32 i;
    if (lba >= lv->sectors)
        return 0;
    for (i = 0; i + 1 < lv->segs && lba >= s->start + s->count; i++)
        s++;
    in = lba - s->start;
    *count = s->count - in;
    if (s->stripes > 1) {
        kam_u64 chunk = in / s->stripe_size;
        *count = s->stripe_size - in % s->stripe_size;
        stripe = chunk % s->stripes;
        in = chunk / s->stripes * s->stripe_size + in % s->stripe_size;
    }
    pv = &lv->pvs->pv[s->pv[stripe]];
    *at = s->at[stripe] + in;
    if (*at >= pv->count)
        return 0;
    if (*count > pv->count - *at)
        *count = pv->count - *at;
    *at += pv->start;
    return pv;
}

static int kam_lv_read(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf) {
    const kam_lv_t *lv = (const kam_lv_t *)ctx;
    while (count > 0) {
        kam_u64 at = 0, room = 0;
        const kam_pv_t *pv = kam_lv_find(lv, lba, &at, &room);
        kam_u32 now = room < count ? (kam_u32)room : count;
        if (!pv || pv->read(pv->ctx, at, now, buf))
            return 1;
        buf += (kam_usize)now * KAM_SECTOR;
        lba += now;
        count -= now;
    }
    return 0;
}

static int kam_lv_place(void *ctx, kam_u64 *lba) {
    kam_u64 at = 0, room = 0;
    const kam_pv_t *pv = kam_lv_find((const kam_lv_t *)ctx, *lba, &at, &room);
    if (!pv)
        return 1;
    *lba = at;
    return pv->place ? pv->place(pv->ctx, lba) : 0;
}

void kam_lv_blk(kam_blk_t *b, kam_lv_t *lv) {
    kam_blk_init(b, kam_lv_read, lv, 0, lv->sectors);
    b->place = kam_lv_place;
}

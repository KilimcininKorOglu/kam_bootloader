/* KAM LUKS reader: the header of LUKS1 (binary) and LUKS2 (JSON), the key
 * slots, and the disk behind them.
 *
 * Everything in a header is hostile. A wrong number may stop the disk from
 * opening, but it must not lead a read out of the disk, ask for memory
 * without a limit, or keep KAM busy for hours. */

#include "kam/luks.h"
#include "kam/json.h"
#include "kam/sha256.h"

#define KAM_LUKS1_BYTES 592u
#define KAM_LUKS1_SLOTS 8u
#define KAM_LUKS1_ACTIVE 0x00AC71F3u
#define KAM_LUKS1_DIGEST 20u
#define KAM_LUKS2_HEAD 4096u
#define KAM_LUKS2_MIN 0x4000u /* a header with its JSON text */
#define KAM_LUKS2_MAX 0x400000u
#define KAM_LUKS_SLOTS 32u
#define KAM_LUKS_SALT 64u
#define KAM_LUKS_KEY 64u      /* AES-256 in XTS mode */
#define KAM_LUKS_STRIPES 4000u /* the only number that is in use */
#define KAM_LUKS_NAME 24u

/* About two minutes on a slow computer. cryptsetup aims at two seconds, and
 * takes no more than 4GB. */
#define KAM_LUKS_ITERATIONS 100000000u
#define KAM_LUKS_BLOCKS 0x400000u
#define KAM_LUKS_WORK 0x10000000ull /* blocks times passes */

typedef enum kam_kdf {
    KAM_KDF_NONE, /* the slot is empty, or not for this reader */
    KAM_KDF_PBKDF2,
    KAM_KDF_ARGON2I,
    KAM_KDF_ARGON2ID
} kam_kdf_t;

typedef struct kam_luks_slot {
    kam_kdf_t kdf;
    kam_hash_t hash; /* of PBKDF2 */
    kam_hash_t af;   /* of the stripes */
    kam_u32 count;   /* iterations or passes */
    kam_u32 blocks;
    kam_u32 lanes;
    kam_u32 priority; /* 2 = first, 1, 0 = never without being asked */
    kam_u32 key;      /* bytes of the key for the area */
    kam_u64 area;     /* first sector */
    kam_usize salt_len;
    kam_u8 salt[KAM_LUKS_SALT];
} kam_luks_slot_t;

/* What a header says. */
typedef struct kam_luks_plan {
    kam_luks_slot_t slot[KAM_LUKS_SLOTS];
    int unknown; /* a slot was left out */
    kam_u32 key; /* bytes of the volume key */
    kam_hash_t hash; /* the digest of the volume key */
    kam_u32 count;
    kam_usize salt_len, digest_len;
    kam_u8 salt[KAM_LUKS_SALT];
    kam_u8 digest[KAM_HASH_MAX];
    kam_u64 data, sectors, iv;
    kam_u32 unit;
} kam_luks_plan_t;

static kam_luks_plan_t kam_plan; /* too large for the stack */

/* ---------------- names ---------------- */

static int kam_luks_magic(const kam_u8 *h, const char *magic) {
    kam_u32 i;
    for (i = 0; i < 4; i++) {
        if (h[i] != (kam_u8)magic[i])
            return 0;
    }
    return h[4] == 0xBA && h[5] == 0xBE;
}

/* A field of n bytes. It may lack the terminator. */
static void kam_luks_field(char *out, const kam_u8 *p, kam_usize n) {
    kam_usize i;
    for (i = 0; i + 1 < n && p[i]; i++)
        out[i] = (char)p[i];
    out[i] = 0;
}

int kam_luks_probe(kam_luks_t *l, kam_blk_t *b) {
    kam_u8 h[KAM_SECTOR];
    if (kam_blk_read(b, 0, h, sizeof(h)) || !kam_luks_magic(h, "LUKS"))
        return 0;
    l->version = kam_be16(h + 6);
    if (l->version != 1 && l->version != 2)
        return 0;
    l->read = b->read;
    l->ctx = b->ctx;
    l->start = b->start;
    l->count = b->bytes / KAM_SECTOR;
    l->open = 0;
    l->home = 0;
    kam_luks_field(l->uuid, h + 168, KAM_LUKS_UUID);
    l->label[0] = 0;
    if (l->version == 2)
        kam_luks_field(l->label, h + 24, KAM_LUKS_LABEL);
    return 1;
}

const char *kam_luks_text(kam_luks_status_t s) {
    switch (s) {
    case KAM_LUKS_WRONG:
        return "wrong passphrase";
    case KAM_LUKS_MEMORY:
        return "a key slot needs more free memory than there is";
    case KAM_LUKS_UNKNOWN:
        return "encrypted in a way that KAM does not know";
    case KAM_LUKS_BROKEN:
        return "the header is damaged";
    default:
        return "open";
    }
}

/* Sectors of the disk. 0 = ok. */
static int kam_luks_raw(const kam_luks_t *l, kam_u64 at, kam_u32 count,
                        kam_u8 *buf) {
    if (at > l->count || count > l->count - at)
        return 1;
    return l->read(l->ctx, l->start + at, count, buf);
}

/* ---------------- LUKS1 ---------------- */

static void kam_copy(kam_u8 *dst, const kam_u8 *src, kam_usize n) {
    while (n-- > 0)
        dst[n] = src[n];
}

static int kam_text_same(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int kam_key_size_ok(kam_u64 n) {
    return n == 32 || n == 64;
}

static void kam_luks1_slot(kam_luks_slot_t *s, const kam_u8 *p) {
    s->count = kam_be32(p + 4);
    s->area = kam_be32(p + 40);
    s->hash = s->af = kam_plan.hash;
    s->key = kam_plan.key;
    s->priority = 1;
    s->salt_len = 32;
    kam_copy(s->salt, p + 8, 32);
    if (kam_be32(p) != KAM_LUKS1_ACTIVE)
        return;
    if (kam_be32(p + 44) == KAM_LUKS_STRIPES)
        s->kdf = KAM_KDF_PBKDF2;
    else
        kam_plan.unknown = 1;
}

static kam_luks_status_t kam_luks1_plan(const kam_luks_t *l) {
    kam_u8 h[KAM_SECTOR * 2];
    char cipher[33], mode[33], hash[33];
    kam_u32 i;
    if (kam_luks_raw(l, 0, 2, h))
        return KAM_LUKS_BROKEN;
    kam_luks_field(cipher, h + 8, 32);
    kam_luks_field(mode, h + 40, 32);
    kam_luks_field(hash, h + 72, 32);
    kam_plan.hash = kam_hash_find(hash);
    kam_plan.key = kam_be32(h + 108);
    if (!kam_text_same(cipher, "aes") || !kam_text_same(mode, "xts-plain64") ||
        kam_plan.hash == KAM_HASH_NONE || !kam_key_size_ok(kam_plan.key))
        return KAM_LUKS_UNKNOWN;
    kam_plan.data = kam_be32(h + 104);
    if (kam_plan.data == 0 || kam_plan.data >= l->count)
        return KAM_LUKS_BROKEN;
    kam_plan.sectors = l->count - kam_plan.data;
    kam_plan.unit = 1;
    kam_plan.digest_len = KAM_LUKS1_DIGEST;
    kam_copy(kam_plan.digest, h + 112, KAM_LUKS1_DIGEST);
    kam_plan.salt_len = 32;
    kam_copy(kam_plan.salt, h + 132, 32);
    kam_plan.count = kam_be32(h + 164);
    for (i = 0; i < KAM_LUKS1_SLOTS; i++)
        kam_luks1_slot(&kam_plan.slot[i], h + 208 + i * 48);
    return KAM_LUKS_OK;
}

/* ---------------- LUKS2: which header ---------------- */

/* The two copies of the header, and where the better one is. */
typedef struct kam_luks2 {
    kam_u8 *buf;
    kam_u64 size; /* of the header with the text */
    kam_u64 at;   /* bytes */
    kam_u64 seqid;
} kam_luks2_t;

static int kam_luks2_size_ok(kam_u64 n) {
    return n >= KAM_LUKS2_MIN && n <= KAM_LUKS2_MAX && (n & (n - 1)) == 0;
}

static int kam_luks2_sum_ok(kam_u8 *h, kam_u64 size) {
    kam_u8 want[KAM_HASH_MAX], sum[32];
    char name[33];
    kam_usize i;
    kam_luks_field(name, h + 72, 32);
    if (!kam_text_same(name, "sha256"))
        return 0;
    kam_copy(want, h + 448, sizeof(want));
    for (i = 0; i < sizeof(want); i++)
        h[448 + i] = 0;
    kam_sha256_once(h, size, sum);
    return kam_ct_eq(sum, want, sizeof(sum));
}

/* Read the copy at this place. 1 = it is complete. */
static int kam_luks2_read(const kam_luks_t *l, kam_luks2_t *h, kam_u64 at,
                          kam_u64 size) {
    if (kam_luks_raw(l, at / KAM_SECTOR, (kam_u32)(size / KAM_SECTOR), h->buf))
        return 0;
    return kam_luks_magic(h->buf, at ? "SKUL" : "LUKS") &&
           kam_be16(h->buf + 6) == 2 && kam_be64(h->buf + 8) == size &&
           kam_be64(h->buf + 256) == at && kam_luks2_sum_ok(h->buf, size);
}

/* Take the copy when it is newer. */
static void kam_luks2_try(const kam_luks_t *l, kam_luks2_t *h, kam_u64 at,
                          kam_u64 size) {
    kam_u64 seqid;
    if (!kam_luks2_read(l, h, at, size))
        return;
    seqid = kam_be64(h->buf + 16);
    if (h->size == 0 || seqid > h->seqid) {
        h->size = size;
        h->at = at;
        h->seqid = seqid;
    }
}

/* The size stands in both copies. When the first one is damaged, only the
 * places are left where the second one may be. */
static int kam_luks2_find(const kam_luks_t *l, kam_luks2_t *h) {
    kam_u8 first[KAM_SECTOR];
    kam_u64 size;
    h->size = 0;
    if (kam_luks_raw(l, 0, 1, first))
        return 0;
    size = kam_be64(first + 8);
    if (kam_luks2_size_ok(size)) {
        kam_luks2_try(l, h, 0, size);
        kam_luks2_try(l, h, size, size);
    }
    for (size = KAM_LUKS2_MIN; h->size == 0 && size <= KAM_LUKS2_MAX; size *= 2)
        kam_luks2_try(l, h, size, size);
    return h->size != 0 && kam_luks2_read(l, h, h->at, h->size);
}

/* ---------------- LUKS2: the text ---------------- */

/* A number of a member, up to max. All ones = missing, or too large. */
#define KAM_NO_NUMBER (~(kam_u64)0)
static kam_u64 kam_member(const kam_json_t *v, const char *name, kam_u64 max) {
    kam_json_t item;
    kam_u64 n;
    if (!kam_json_get(v, name, &item) || !kam_json_number(&item, &n) || n > max)
        return KAM_NO_NUMBER;
    return n;
}

static int kam_member_is(const kam_json_t *v, const char *name,
                         const char *text) {
    kam_json_t item;
    return kam_json_get(v, name, &item) && kam_json_is(&item, text);
}

static kam_hash_t kam_member_hash(const kam_json_t *v) {
    kam_json_t item;
    char name[KAM_LUKS_NAME];
    if (!kam_json_get(v, "hash", &item) ||
        !kam_json_text(&item, name, sizeof(name)))
        return KAM_HASH_NONE;
    return kam_hash_find(name);
}

static int kam_member_bytes(const kam_json_t *v, const char *name, kam_u8 *out,
                            kam_usize cap, kam_usize *len) {
    kam_json_t item;
    return kam_json_get(v, name, &item) &&
           kam_json_bytes(&item, out, cap, len) && *len > 0;
}

/* 1 = the array has this name in it. */
static int kam_has_name(const kam_json_t *v, const char *list,
                        const kam_json_t *name) {
    kam_json_t array, none, item;
    char text[KAM_LUKS_NAME];
    kam_usize pos = 0;
    if (!kam_json_text(name, text, sizeof(text)) ||
        !kam_json_get(v, list, &array))
        return 0;
    while (kam_json_next(&array, &pos, &none, &item)) {
        if (kam_json_is(&item, text))
            return 1;
    }
    return 0;
}

static kam_kdf_t kam_luks2_argon(kam_luks_slot_t *s, const kam_json_t *kdf) {
    kam_u64 passes = kam_member(kdf, "time", KAM_LUKS_WORK);
    kam_u64 blocks = kam_member(kdf, "memory", KAM_LUKS_BLOCKS);
    kam_u64 lanes = kam_member(kdf, "cpus", 255);
    if (passes == KAM_NO_NUMBER || blocks == KAM_NO_NUMBER ||
        lanes == KAM_NO_NUMBER || passes == 0 || lanes == 0 ||
        blocks < 8 * lanes || passes * blocks > KAM_LUKS_WORK)
        return KAM_KDF_NONE;
    s->count = (kam_u32)passes;
    s->blocks = (kam_u32)blocks;
    s->lanes = (kam_u32)lanes;
    return kam_member_is(kdf, "type", "argon2id")  ? KAM_KDF_ARGON2ID
           : kam_member_is(kdf, "type", "argon2i") ? KAM_KDF_ARGON2I
                                                   : KAM_KDF_NONE;
}

static kam_kdf_t kam_luks2_kdf(kam_luks_slot_t *s, const kam_json_t *slot) {
    kam_json_t kdf;
    kam_u64 count;
    if (!kam_json_get(slot, "kdf", &kdf) ||
        !kam_member_bytes(&kdf, "salt", s->salt, sizeof(s->salt),
                          &s->salt_len))
        return KAM_KDF_NONE;
    if (!kam_member_is(&kdf, "type", "pbkdf2"))
        return kam_luks2_argon(s, &kdf);
    count = kam_member(&kdf, "iterations", KAM_LUKS_ITERATIONS);
    s->hash = kam_member_hash(&kdf);
    if (count == KAM_NO_NUMBER || count == 0 || s->hash == KAM_HASH_NONE)
        return KAM_KDF_NONE;
    s->count = (kam_u32)count;
    return KAM_KDF_PBKDF2;
}

/* 1 = the key is stored in the one way that KAM reads. */
static int kam_luks2_area_known(const kam_json_t *area, const kam_json_t *af) {
    return kam_member_is(area, "type", "raw") &&
           kam_member_is(area, "encryption", "aes-xts-plain64") &&
           kam_member_is(af, "type", "luks1") &&
           kam_member(af, "stripes", KAM_LUKS_STRIPES) == KAM_LUKS_STRIPES;
}

/* Where the slot has its key, and how that is encrypted. */
static int kam_luks2_area(kam_luks_slot_t *s, const kam_json_t *slot) {
    kam_json_t area, af;
    kam_u64 key, at;
    if (!kam_json_get(slot, "area", &area) || !kam_json_get(slot, "af", &af) ||
        !kam_luks2_area_known(&area, &af))
        return 0;
    key = kam_member(&area, "key_size", KAM_LUKS_KEY);
    at = kam_member(&area, "offset", KAM_NO_NUMBER - 1);
    s->af = kam_member_hash(&af);
    if (!kam_key_size_ok(key) || at == KAM_NO_NUMBER || at % KAM_SECTOR != 0 ||
        s->af == KAM_HASH_NONE)
        return 0;
    s->key = (kam_u32)key;
    s->area = at / KAM_SECTOR;
    return 1;
}

static void kam_luks2_slot(kam_luks_slot_t *s, const kam_json_t *slot) {
    kam_u64 priority = kam_member(slot, "priority", 2);
    s->priority = priority == KAM_NO_NUMBER ? 1 : (kam_u32)priority;
    if (kam_member_is(slot, "type", "luks2") &&
        kam_member(slot, "key_size", KAM_LUKS_KEY) == kam_plan.key &&
        kam_luks2_area(s, slot))
        s->kdf = kam_luks2_kdf(s, slot);
    if (s->kdf == KAM_KDF_NONE)
        kam_plan.unknown = 1;
}

/* The bytes of the segment that starts at the byte at, or KAM_NO_NUMBER. */
static kam_u64 kam_luks2_size(const kam_luks_t *l, const kam_json_t *segment,
                              kam_u64 at) {
    kam_u64 rest = l->count * KAM_SECTOR - at;
    if (kam_member_is(segment, "size", "dynamic"))
        return rest;
    return kam_member(segment, "size", rest);
}

/* Place and sectors of the data. */
static int kam_luks2_place(const kam_luks_t *l, const kam_json_t *segment) {
    kam_u64 at = kam_member(segment, "offset", l->count * KAM_SECTOR);
    kam_u64 unit = kam_member(segment, "sector_size", KAM_LUKS_UNIT);
    kam_u64 bytes;
    kam_plan.iv = kam_member(segment, "iv_tweak", KAM_NO_NUMBER - 1);
    if (at == KAM_NO_NUMBER || unit < KAM_SECTOR || unit > KAM_LUKS_UNIT ||
        (unit & (unit - 1)) != 0 || at % unit != 0 ||
        kam_plan.iv == KAM_NO_NUMBER)
        return 0;
    bytes = kam_luks2_size(l, segment, at);
    if (bytes == KAM_NO_NUMBER)
        return 0;
    kam_plan.data = at / KAM_SECTOR;
    kam_plan.unit = (kam_u32)(unit / KAM_SECTOR);
    kam_plan.sectors = bytes / unit * kam_plan.unit;
    return kam_plan.sectors != 0;
}

/* The one segment. More of them exist only while the disk is encrypted anew,
 * and an integrity means another layout. */
static kam_luks_status_t kam_luks2_segment(const kam_luks_t *l,
                                           const kam_json_t *root,
                                           kam_json_t *name) {
    kam_json_t segments, segment, other, item;
    kam_usize pos = 0;
    if (!kam_json_get(root, "segments", &segments) ||
        !kam_json_next(&segments, &pos, name, &segment))
        return KAM_LUKS_BROKEN;
    if (kam_json_next(&segments, &pos, &other, &item) ||
        !kam_member_is(&segment, "type", "crypt") ||
        !kam_member_is(&segment, "encryption", "aes-xts-plain64") ||
        kam_json_get(&segment, "integrity", &item))
        return KAM_LUKS_UNKNOWN;
    return kam_luks2_place(l, &segment) ? KAM_LUKS_OK : KAM_LUKS_BROKEN;
}

/* The digest that belongs to the segment. */
static int kam_luks2_digest(const kam_json_t *root, const kam_json_t *segment,
                            kam_json_t *digest) {
    kam_json_t digests, name;
    kam_usize pos = 0;
    kam_u64 count;
    if (!kam_json_get(root, "digests", &digests))
        return 0;
    do {
        if (!kam_json_next(&digests, &pos, &name, digest))
            return 0;
    } while (!kam_has_name(digest, "segments", segment));
    count = kam_member(digest, "iterations", KAM_LUKS_ITERATIONS);
    kam_plan.hash = kam_member_hash(digest);
    if (!kam_member_is(digest, "type", "pbkdf2") || count == KAM_NO_NUMBER ||
        kam_plan.hash == KAM_HASH_NONE)
        return 0;
    kam_plan.count = (kam_u32)count;
    return kam_member_bytes(digest, "salt", kam_plan.salt,
                            sizeof(kam_plan.salt), &kam_plan.salt_len) &&
           kam_member_bytes(digest, "digest", kam_plan.digest,
                            sizeof(kam_plan.digest), &kam_plan.digest_len);
}

/* The slots with the volume key. A slot of another digest holds a key for
 * something else. */
static kam_luks_status_t kam_luks2_slots(const kam_json_t *root,
                                         const kam_json_t *digest) {
    kam_json_t slots, name, slot;
    kam_usize pos = 0;
    kam_u32 n = 0;
    if (!kam_json_get(root, "keyslots", &slots))
        return KAM_LUKS_BROKEN;
    while (n < KAM_LUKS_SLOTS && kam_json_next(&slots, &pos, &name, &slot)) {
        kam_u64 key;
        if (!kam_has_name(digest, "keyslots", &name))
            continue;
        key = kam_member(&slot, "key_size", KAM_LUKS_KEY);
        if (kam_plan.key == 0 && kam_key_size_ok(key))
            kam_plan.key = (kam_u32)key;
        kam_luks2_slot(&kam_plan.slot[n++], &slot);
    }
    return kam_plan.key ? KAM_LUKS_OK : KAM_LUKS_UNKNOWN;
}

/* A requirement says that a reader has to know more than the format. */
static int kam_luks2_requires(const kam_json_t *root) {
    kam_json_t config, list, name, item;
    kam_usize pos = 0;
    if (!kam_json_get(root, "config", &config) ||
        !kam_json_get(&config, "requirements", &list))
        return 0;
    if (*list.at == '{' && !kam_json_get(&list, "mandatory", &list))
        return 0;
    return kam_json_next(&list, &pos, &name, &item);
}

static kam_luks_status_t kam_luks2_text(const kam_luks_t *l, const char *text,
                                        kam_usize n) {
    kam_json_t root, segment, digest;
    kam_luks_status_t s;
    if (!kam_json_open(&root, text, n))
        return KAM_LUKS_BROKEN;
    if (kam_luks2_requires(&root))
        return KAM_LUKS_UNKNOWN;
    s = kam_luks2_segment(l, &root, &segment);
    if (s != KAM_LUKS_OK)
        return s;
    if (!kam_luks2_digest(&root, &segment, &digest))
        return KAM_LUKS_UNKNOWN;
    return kam_luks2_slots(&root, &digest);
}

static kam_luks_status_t kam_luks2_plan(const kam_luks_t *l,
                                        const kam_mem_t *mem) {
    kam_luks_status_t s = KAM_LUKS_BROKEN;
    kam_u64 room = l->count * KAM_SECTOR;
    kam_luks2_t h;
    if (room > KAM_LUKS2_MAX)
        room = KAM_LUKS2_MAX;
    h.buf = (kam_u8 *)mem->get(mem->ctx, room);
    if (!h.buf)
        return KAM_LUKS_MEMORY;
    if (kam_luks2_find(l, &h))
        s = kam_luks2_text(l, (const char *)h.buf + KAM_LUKS2_HEAD,
                           h.size - KAM_LUKS2_HEAD);
    mem->put(mem->ctx, h.buf, room);
    return s;
}

/* ---------------- key slots ---------------- */

/* The key for the area of a slot. 0 = not enough memory. */
static int kam_slot_key(const kam_luks_slot_t *s, const kam_u8 *pass,
                        kam_usize len, const kam_mem_t *mem, kam_u8 *key) {
    kam_argon2_t a;
    void *work;
    if (s->kdf == KAM_KDF_PBKDF2) {
        kam_pbkdf2(s->hash, pass, len, s->salt, s->salt_len, s->count, key,
                   s->key);
        return 1;
    }
    work = mem->get(mem->ctx, (kam_u64)s->blocks * 1024);
    if (!work)
        return 0;
    a.id = s->kdf == KAM_KDF_ARGON2ID;
    a.passes = s->count;
    a.blocks = s->blocks;
    a.lanes = s->lanes;
    kam_argon2(&a, pass, len, s->salt, s->salt_len, work, key, s->key);
    mem->put(mem->ctx, work, (kam_u64)s->blocks * 1024);
    return 1;
}

/* Spread each bit of the key over all of it. */
static void kam_af_diffuse(kam_hash_t h, kam_u8 *key, kam_usize n) {
    kam_usize size = kam_hash_size(h), at, i;
    kam_u8 sum[KAM_HASH_MAX], number[4] = {0, 0, 0, 0};
    for (at = 0; at < n; at += size) {
        kam_usize now = n - at < size ? n - at : size;
        kam_hash_two(h, number, sizeof(number), key + at, now, sum);
        for (i = 0; i < now; i++)
            key[at + i] = sum[i];
        number[3]++;
    }
    kam_wipe(sum, sizeof(sum));
}

/* The volume key from its stripes. A sector holds whole ones. 0 = ok. */
static int kam_af_merge(const kam_luks_t *l, const kam_luks_slot_t *s,
                        const kam_xts_t *x, kam_u8 *key) {
    kam_u8 sector[KAM_SECTOR];
    kam_u32 n = kam_plan.key, stripe, i;
    int failed = 0;
    for (i = 0; i < n; i++)
        key[i] = 0;
    for (stripe = 0; stripe < KAM_LUKS_STRIPES && !failed; stripe++) {
        kam_u32 at = stripe * n % KAM_SECTOR;
        kam_u64 number = stripe * n / KAM_SECTOR;
        if (at == 0) {
            failed = kam_luks_raw(l, s->area + number, 1, sector);
            kam_xts_decrypt(x, sector, KAM_SECTOR, KAM_SECTOR, number, 1);
        }
        for (i = 0; i < n; i++)
            key[i] ^= sector[at + i];
        if (stripe + 1 < KAM_LUKS_STRIPES)
            kam_af_diffuse(s->af, key, n);
    }
    kam_wipe(sector, sizeof(sector));
    return failed;
}

static int kam_key_right(const kam_u8 *key) {
    kam_u8 sum[KAM_HASH_MAX];
    kam_pbkdf2(kam_plan.hash, key, kam_plan.key, kam_plan.salt,
               kam_plan.salt_len, kam_plan.count, sum, kam_plan.digest_len);
    return kam_ct_eq(sum, kam_plan.digest, kam_plan.digest_len);
}

/* Try one slot. key gets the volume key, 64 bytes. */
static kam_luks_status_t kam_try_slot(kam_luks_t *l, const kam_luks_slot_t *s,
                                      const kam_u8 *pass, kam_usize len,
                                      const kam_mem_t *mem, kam_u8 *key) {
    kam_u8 area_key[KAM_LUKS_KEY];
    int failed;
    if (!kam_slot_key(s, pass, len, mem, area_key))
        return KAM_LUKS_MEMORY;
    /* The schedule of the volume key goes into the same place later. */
    kam_xts_init(&l->xts, area_key, s->key);
    failed = kam_af_merge(l, s, &l->xts, key);
    kam_wipe(area_key, sizeof(area_key));
    kam_wipe(&l->xts, sizeof(l->xts));
    if (failed)
        return KAM_LUKS_BROKEN;
    return kam_key_right(key) ? KAM_LUKS_OK : KAM_LUKS_WRONG;
}

/* The slots of one priority. s keeps the reason that says most: a slot that
 * was not tried may be the right one. */
static kam_luks_status_t kam_try_slots(kam_luks_t *l, kam_u32 priority,
                                       const kam_u8 *pass, kam_usize len,
                                       const kam_mem_t *mem, kam_u8 *key,
                                       kam_luks_status_t s) {
    kam_u32 i;
    for (i = 0; i < KAM_LUKS_SLOTS; i++) {
        const kam_luks_slot_t *slot = &kam_plan.slot[i];
        kam_luks_status_t now;
        if (slot->kdf == KAM_KDF_NONE || slot->priority != priority)
            continue;
        now = kam_try_slot(l, slot, pass, len, mem, key);
        if (now == KAM_LUKS_OK)
            return now;
        if (now > s)
            s = now;
    }
    return s;
}

static int kam_plan_sane(void) {
    kam_u32 i;
    if (kam_plan.count == 0 || kam_plan.count > KAM_LUKS_ITERATIONS)
        return 0;
    for (i = 0; i < KAM_LUKS_SLOTS; i++) {
        kam_luks_slot_t *s = &kam_plan.slot[i];
        if (s->kdf != KAM_KDF_NONE &&
            (s->count == 0 || s->count > KAM_LUKS_ITERATIONS)) {
            s->kdf = KAM_KDF_NONE;
            kam_plan.unknown = 1;
        }
    }
    return 1;
}

static kam_luks_status_t kam_luks_plan(const kam_luks_t *l,
                                       const kam_mem_t *mem) {
    kam_luks_status_t s;
    kam_wipe(&kam_plan, sizeof(kam_plan));
    s = l->version == 1 ? kam_luks1_plan(l) : kam_luks2_plan(l, mem);
    if (s == KAM_LUKS_OK && !kam_plan_sane())
        return KAM_LUKS_BROKEN;
    return s;
}

kam_luks_status_t kam_luks_unlock(kam_luks_t *l, const kam_u8 *pass,
                                  kam_usize len, const kam_mem_t *mem) {
    kam_u8 key[KAM_LUKS_KEY];
    kam_luks_status_t s = kam_luks_plan(l, mem);
    kam_u32 priority;
    if (s != KAM_LUKS_OK)
        return s;
    s = KAM_LUKS_WRONG;
    for (priority = 2; priority > 0 && s != KAM_LUKS_OK; priority--)
        s = kam_try_slots(l, priority, pass, len, mem, key, s);
    if (s == KAM_LUKS_WRONG && kam_plan.unknown)
        s = KAM_LUKS_UNKNOWN;
    if (s == KAM_LUKS_OK) {
        kam_xts_init(&l->xts, key, kam_plan.key);
        l->data = kam_plan.data;
        l->sectors = kam_plan.sectors;
        l->iv = kam_plan.iv;
        l->unit = kam_plan.unit;
        l->open = 1;
    }
    kam_wipe(key, sizeof(key));
    return s;
}

/* ---------------- the open disk ---------------- */

/* Whole units. */
static int kam_luks_units(const kam_luks_t *l, kam_u64 lba, kam_u32 count,
                          kam_u8 *buf) {
    if (kam_luks_raw(l, l->data + lba, count, buf))
        return 1;
    kam_xts_decrypt(&l->xts, buf, (kam_usize)count * KAM_SECTOR,
                    l->unit * KAM_SECTOR, l->iv + lba, l->unit);
    return 0;
}

/* A part of one unit. */
static int kam_luks_piece(kam_luks_t *l, kam_u64 lba, kam_u32 count,
                          kam_u8 *buf) {
    kam_u32 in = (kam_u32)(lba % l->unit);
    if (kam_luks_units(l, lba - in, l->unit, l->part))
        return 1;
    kam_copy(buf, l->part + in * KAM_SECTOR, (kam_usize)count * KAM_SECTOR);
    return 0;
}

static int kam_luks_read(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf) {
    kam_luks_t *l = (kam_luks_t *)ctx;
    if (!l->open || lba > l->sectors || count > l->sectors - lba)
        return 1;
    while (count > 0) {
        kam_u32 in = (kam_u32)(lba % l->unit);
        kam_u32 now = count - count % l->unit;
        int failed;
        if (in != 0 || now == 0) {
            now = l->unit - in < count ? l->unit - in : count;
            failed = kam_luks_piece(l, lba, now, buf);
        } else {
            failed = kam_luks_units(l, lba, now, buf);
        }
        if (failed)
            return 1;
        buf += (kam_usize)now * KAM_SECTOR;
        lba += now;
        count -= now;
    }
    return 0;
}

/* A write in place would put plain text among the encrypted sectors. */
static int kam_luks_place(void *ctx, kam_u64 *lba) {
    (void)ctx;
    (void)lba;
    return 1;
}

void kam_luks_blk(kam_blk_t *b, kam_luks_t *l) {
    kam_blk_init(b, kam_luks_read, l, 0, l->sectors);
    b->place = kam_luks_place;
}

void kam_luks_close(kam_luks_t *l) {
    l->open = 0;
    kam_wipe(&l->xts, sizeof(l->xts));
    kam_wipe(l->part, sizeof(l->part));
}

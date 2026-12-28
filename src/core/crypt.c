/* KAM cryptography for encrypted disks: the parts that the libraries do not
 * have, and the calls into them. */

#include "kam/crypt.h"
#include "kam/sha256.h" /* kam_wipe */

#include "inner.h" /* BearSSL: its AES has no public XTS mode */
#include "monocypher.h"

#define KAM_AES 16u
#define KAM_LANES 4u /* blocks that the AES code takes at once */

/* ---------------- hashes ---------------- */

static const struct {
    const char *name;
    const br_hash_class *hash;
    kam_usize size;
} kam_hashes[] = {
    [KAM_HASH_SHA1] = {"sha1", &br_sha1_vtable, br_sha1_SIZE},
    [KAM_HASH_SHA256] = {"sha256", &br_sha256_vtable, br_sha256_SIZE},
    [KAM_HASH_SHA512] = {"sha512", &br_sha512_vtable, br_sha512_SIZE},
};

static int kam_name_is(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

kam_hash_t kam_hash_find(const char *name) {
    int h;
    for (h = KAM_HASH_SHA1; h <= KAM_HASH_SHA512; h++) {
        if (kam_name_is(kam_hashes[h].name, name))
            return (kam_hash_t)h;
    }
    return KAM_HASH_NONE;
}

kam_usize kam_hash_size(kam_hash_t h) {
    return kam_hashes[h].size;
}

void kam_hash_two(kam_hash_t h, const void *a, kam_usize an, const void *b,
                  kam_usize bn, kam_u8 *out) {
    const br_hash_class *hash = kam_hashes[h].hash;
    br_hash_compat_context c;
    hash->init(&c.vtable);
    hash->update(&c.vtable, a, an);
    hash->update(&c.vtable, b, bn);
    hash->out(&c.vtable, out);
    kam_wipe(&c, sizeof(c));
}

/* ---------------- keys from a passphrase ---------------- */

/* One block of the output, with the number n. */
static void kam_pbkdf2_block(const br_hmac_key_context *key,
                             const kam_u8 *salt, kam_usize salt_len,
                             kam_u32 iterations, kam_u32 n, kam_u8 *sum) {
    kam_u8 last[KAM_HASH_MAX], number[4];
    br_hmac_context c;
    kam_usize size, i;
    br_enc32be(number, n);
    br_hmac_init(&c, key, 0);
    br_hmac_update(&c, salt, salt_len);
    br_hmac_update(&c, number, sizeof(number));
    size = br_hmac_out(&c, last);
    for (i = 0; i < size; i++)
        sum[i] = last[i];
    while (--iterations > 0) {
        br_hmac_init(&c, key, 0);
        br_hmac_update(&c, last, size);
        br_hmac_out(&c, last);
        for (i = 0; i < size; i++)
            sum[i] ^= last[i];
    }
    kam_wipe(last, sizeof(last));
    kam_wipe(&c, sizeof(c));
}

void kam_pbkdf2(kam_hash_t h, const kam_u8 *pass, kam_usize pass_len,
                const kam_u8 *salt, kam_usize salt_len, kam_u32 iterations,
                kam_u8 *out, kam_usize out_len) {
    kam_usize size = kam_hash_size(h), at, i;
    kam_u8 sum[KAM_HASH_MAX];
    br_hmac_key_context key;
    kam_u32 n = 0;
    br_hmac_key_init(&key, kam_hashes[h].hash, pass, pass_len);
    for (at = 0; at < out_len; at += size) {
        kam_pbkdf2_block(&key, salt, salt_len, iterations, ++n, sum);
        for (i = 0; i < size && at + i < out_len; i++)
            out[at + i] = sum[i];
    }
    kam_wipe(sum, sizeof(sum));
    kam_wipe(&key, sizeof(key));
}

void kam_argon2(const kam_argon2_t *a, const kam_u8 *pass, kam_usize pass_len,
                const kam_u8 *salt, kam_usize salt_len, void *work,
                kam_u8 *out, kam_usize out_len) {
    crypto_argon2_config config;
    crypto_argon2_inputs in;
    config.algorithm = a->id ? CRYPTO_ARGON2_ID : CRYPTO_ARGON2_I;
    config.nb_blocks = a->blocks;
    config.nb_passes = a->passes;
    config.nb_lanes = a->lanes;
    in.pass = pass;
    in.pass_size = (kam_u32)pass_len;
    in.salt = salt;
    in.salt_size = (kam_u32)salt_len;
    crypto_argon2(out, (kam_u32)out_len, work, config, in,
                  crypto_argon2_no_extras);
}

/* ---------------- AES-XTS (IEEE 1619) ---------------- */

static int kam_xts_key(kam_u64 *out, const kam_u8 *key, kam_usize len,
                       kam_u32 *rounds) {
    uint64_t packed[30], all[KAM_XTS_WORDS];
    kam_usize i;
    *rounds = br_aes_ct64_keysched(packed, key, len);
    br_aes_ct64_skey_expand(all, *rounds, packed);
    for (i = 0; i < KAM_XTS_WORDS; i++)
        out[i] = i < (*rounds + 1) * 8u ? all[i] : 0;
    kam_wipe(packed, sizeof(packed));
    kam_wipe(all, sizeof(all));
    return 1;
}

int kam_xts_init(kam_xts_t *x, const kam_u8 *key, kam_usize len) {
    if (len != 32 && len != 64)
        return 0;
    return kam_xts_key(x->data, key, len / 2, &x->rounds) &&
           kam_xts_key(x->tweak, key + len / 2, len / 2, &x->rounds);
}

typedef void (*kam_aes_fn)(unsigned rounds, const uint64_t *key, uint64_t *q);

/* Four blocks, as 16 words. */
static void kam_aes_run(kam_aes_fn run, kam_u32 rounds, const kam_u64 *key,
                        uint32_t *w) {
    uint64_t q[8];
    int i;
    for (i = 0; i < 4; i++)
        br_aes_ct64_interleave_in(&q[i], &q[i + 4], w + i * 4);
    br_aes_ct64_ortho(q);
    run(rounds, (const uint64_t *)key, q);
    br_aes_ct64_ortho(q);
    for (i = 0; i < 4; i++)
        br_aes_ct64_interleave_out(w + i * 4, q[i], q[i + 4]);
}

/* The tweak of the next block: times x in GF(2^128). */
static void kam_xts_double(kam_u64 t[2]) {
    kam_u64 carry = t[1] >> 63;
    t[1] = t[1] << 1 | t[0] >> 63;
    t[0] = t[0] << 1 ^ (carry * 0x87u);
}

/* Four blocks at p, with the tweak t of the first one. */
static void kam_xts_four(const kam_xts_t *x, kam_u8 *p, kam_u64 t[2]) {
    uint32_t w[16], mask[16];
    kam_u32 i;
    for (i = 0; i < KAM_LANES; i++) {
        mask[i * 4] = (uint32_t)t[0];
        mask[i * 4 + 1] = (uint32_t)(t[0] >> 32);
        mask[i * 4 + 2] = (uint32_t)t[1];
        mask[i * 4 + 3] = (uint32_t)(t[1] >> 32);
        kam_xts_double(t);
    }
    br_range_dec32le(w, 16, p);
    for (i = 0; i < 16; i++)
        w[i] ^= mask[i];
    kam_aes_run(br_aes_ct64_bitslice_decrypt, x->rounds, x->data, w);
    for (i = 0; i < 16; i++)
        w[i] ^= mask[i];
    br_range_enc32le(p, w, 16);
}

/* The first tweaks of four pieces: their numbers, encrypted. */
static void kam_xts_tweaks(const kam_xts_t *x, kam_u64 first, kam_u32 step,
                           kam_u64 t[KAM_LANES][2]) {
    uint32_t w[16];
    kam_u32 i;
    for (i = 0; i < KAM_LANES; i++) {
        kam_u64 n = first + (kam_u64)i * step;
        w[i * 4] = (uint32_t)n;
        w[i * 4 + 1] = (uint32_t)(n >> 32);
        w[i * 4 + 2] = w[i * 4 + 3] = 0;
    }
    kam_aes_run(br_aes_ct64_bitslice_encrypt, x->rounds, x->tweak, w);
    for (i = 0; i < KAM_LANES; i++) {
        t[i][0] = w[i * 4] | (kam_u64)w[i * 4 + 1] << 32;
        t[i][1] = w[i * 4 + 2] | (kam_u64)w[i * 4 + 3] << 32;
    }
}

void kam_xts_decrypt(const kam_xts_t *x, kam_u8 *buf, kam_usize n,
                     kam_u32 size, kam_u64 first, kam_u32 step) {
    kam_u64 t[KAM_LANES][2];
    kam_usize at;
    kam_u32 lane = 0;
    for (; n > 0; n -= size) {
        if (lane == 0)
            kam_xts_tweaks(x, first, step, t);
        for (at = 0; at < size; at += KAM_AES * KAM_LANES)
            kam_xts_four(x, buf + at, t[lane]);
        buf += size;
        first += step;
        lane = (lane + 1) % KAM_LANES;
    }
}

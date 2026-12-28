#ifndef KAM_CRYPT_H
#define KAM_CRYPT_H

/* What encrypted disks need, on top of the libraries in third_party: AES in
 * XTS mode with constant-time code, PBKDF2 and Argon2. */

#include "types.h"

typedef enum kam_hash {
    KAM_HASH_NONE,
    KAM_HASH_SHA1,
    KAM_HASH_SHA256,
    KAM_HASH_SHA512
} kam_hash_t;

#define KAM_HASH_MAX 64u /* bytes of the longest one */

/* The hash with the name that Linux gives it. */
kam_hash_t kam_hash_find(const char *name);

kam_usize kam_hash_size(kam_hash_t h);

/* The hash of a, then b. */
void kam_hash_two(kam_hash_t h, const void *a, kam_usize an, const void *b,
                  kam_usize bn, kam_u8 *out);

void kam_pbkdf2(kam_hash_t h, const kam_u8 *pass, kam_usize pass_len,
                const kam_u8 *salt, kam_usize salt_len, kam_u32 iterations,
                kam_u8 *out, kam_usize out_len);

typedef struct kam_argon2 {
    int id; /* 1 = Argon2id, 0 = Argon2i */
    kam_u32 passes;
    kam_u32 blocks; /* of 1KB, 8 or more for each lane */
    kam_u32 lanes;
} kam_argon2_t;

/* work has the blocks, and is zero afterwards. */
void kam_argon2(const kam_argon2_t *a, const kam_u8 *pass, kam_usize pass_len,
                const kam_u8 *salt, kam_usize salt_len, void *work,
                kam_u8 *out, kam_usize out_len);

#define KAM_XTS_WORDS 120u

/* The two keys, spread out for all rounds. */
typedef struct kam_xts {
    kam_u32 rounds;
    kam_u64 data[KAM_XTS_WORDS];
    kam_u64 tweak[KAM_XTS_WORDS];
} kam_xts_t;

/* 32 or 64 bytes: AES-128 or AES-256. 0 = another size. */
int kam_xts_init(kam_xts_t *x, const kam_u8 *key, kam_usize len);

/* Decrypt n bytes where they are, a multiple of size, which is a multiple of
 * 64. Each piece of size bytes has a number, first and then step more each
 * time ("plain64"). */
void kam_xts_decrypt(const kam_xts_t *x, kam_u8 *buf, kam_usize n,
                     kam_u32 size, kam_u64 first, kam_u32 step);

#endif

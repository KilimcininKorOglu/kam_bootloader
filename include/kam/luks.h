#ifndef KAM_LUKS_H
#define KAM_LUKS_H

/* Encrypted disks of Linux (LUKS1 and LUKS2), read-only: AES in XTS mode,
 * keys from PBKDF2 or Argon2. */

#include "types.h"
#include "blk.h"
#include "crypt.h"

#define KAM_LUKS_UUID 40u
#define KAM_LUKS_LABEL 48u
#define KAM_LUKS_UNIT 4096u /* the largest sector of the encryption */
#define KAM_PASS_BYTES 512u /* the longest passphrase that cryptsetup takes */

/* Large memory for a short time. get returns 0 when there is not so much. */
typedef struct kam_mem {
    void *(*get)(void *ctx, kam_u64 bytes);
    void (*put)(void *ctx, void *at, kam_u64 bytes);
    void *ctx;
} kam_mem_t;

typedef struct kam_luks {
    kam_disk_read_fn read; /* the disk below */
    void *ctx;
    kam_u64 start; /* sectors */
    kam_u64 count;
    kam_u32 version;
    char uuid[KAM_LUKS_UUID];
    char label[KAM_LUKS_LABEL]; /* "" = none */
    int home; /* KAM.INI names it: the disk of the installed system */
    /* Once it is open. */
    int open;
    kam_u64 data;    /* first sector of the encrypted data, from start on */
    kam_u64 sectors; /* of the data */
    kam_u64 iv;      /* number of the first sector */
    kam_u32 unit;    /* sectors that are encrypted as one */
    kam_xts_t xts;
    kam_u8 part[KAM_LUKS_UNIT];
} kam_luks_t;

typedef enum kam_luks_status {
    KAM_LUKS_OK,
    KAM_LUKS_WRONG,   /* no key slot takes the passphrase */
    KAM_LUKS_MEMORY,  /* a key slot wants more memory than there is */
    KAM_LUKS_UNKNOWN, /* encrypted in a way that KAM does not know */
    KAM_LUKS_BROKEN   /* the header is damaged, or cannot be read */
} kam_luks_status_t;

/* 1 = b is an encrypted disk. l has its names then. */
int kam_luks_probe(kam_luks_t *l, kam_blk_t *b);

/* Open it with a passphrase, which the caller wipes. */
kam_luks_status_t kam_luks_unlock(kam_luks_t *l, const kam_u8 *pass,
                                  kam_usize len, const kam_mem_t *mem);

/* What went wrong, for the screen. */
const char *kam_luks_text(kam_luks_status_t s);

/* b becomes the open disk. l must stay in memory. */
void kam_luks_blk(kam_blk_t *b, kam_luks_t *l);

/* Forget the key. A read fails from now on. */
void kam_luks_close(kam_luks_t *l);

#endif

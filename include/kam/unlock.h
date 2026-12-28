#ifndef KAM_UNLOCK_H
#define KAM_UNLOCK_H

/* Asks for the passphrase of an encrypted disk, on both paths. Disks that
 * KAM.INI names with "unlock" are asked for before the menu, the others have
 * an entry in the menu. */

#include "types.h"
#include "config.h"
#include "luks.h"

#define KAM_CRYPTS_MAX 8u /* encrypted disks */
#define KAM_UNLOCK_TRIES 3

typedef struct kam_passphrase {
    kam_u8 text[KAM_PASS_BYTES];
    kam_usize n;
} kam_passphrase_t;

/* Put one typed character into the passphrase, as UTF-8. Backspace takes the
 * last one away. 1 = a character was added. */
int kam_passphrase_key(kam_passphrase_t *p, kam_u32 key);

typedef struct kam_asker {
    void *ctx;
    void (*print)(void *ctx, const char *text);
    void (*star)(void *ctx);      /* a character was typed */
    kam_u32 (*key)(void *ctx);    /* waits. KAM_KEY_ESC = give up */
    const kam_mem_t *mem;
} kam_asker_t;

/* Ask until the disk is open, the user gives up, or no passphrase can help.
 * 1 = it is open. */
int kam_unlock_ask(kam_luks_t *l, const kam_asker_t *a);

/* 1 = KAM.INI wants this disk open before the menu. */
int kam_unlock_wanted(const kam_config_t *cfg, const kam_luks_t *l);

/* An entry that opens the disk. */
void kam_unlock_add(kam_list_t *list, const kam_luks_t *l);

/* 1 = the entry e opens this disk. */
int kam_unlock_opens(const kam_entry_t *e, const kam_luks_t *l);

#endif

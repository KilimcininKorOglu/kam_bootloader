#ifndef KAM_STATE_H
#define KAM_STATE_H

/* What KAM remembers from one start to the next: the entry that was started
 * last, and the one before it. It is in the file STATE next to KAM.INI:
 *
 *     0  "KAMSTATE"
 *     8  version, 1
 *    16  ID of the last entry
 *    32  ID of the entry before it
 *   504  start of the SHA-256 of the bytes before
 *
 * The installer makes the file, with the first 8 bytes alone. KAM never
 * makes it or changes its size: it writes over the one sector that is there,
 * so no structure of the file system changes. Without the file, or with
 * other bytes at its start, nothing is remembered. What stands in the file
 * can only pick an entry that the menu has anyway. */

#include "types.h"
#include "config.h"

#define KAM_STATE_BYTES 512u

typedef struct kam_state {
    int usable; /* the file is there and is one of KAM */
    kam_u8 last[KAM_ID_BYTES]; /* zeros = none */
    kam_u8 before[KAM_ID_BYTES];
} kam_state_t;

/* Take what a file holds. Damage reads as nothing remembered. */
void kam_state_read(kam_state_t *s, const kam_u8 *buf, kam_usize n);
void kam_state_write(const kam_state_t *s, kam_u8 *buf);

/* buf starts like a file of KAM. */
int kam_state_magic(const kam_u8 *buf);

/* Give an entry its ID. place tells its volume apart from the others and
 * stays the same from start to start. */
void kam_state_id(kam_entry_t *e, const void *place, kam_usize n);

/* Mark the remembered entries for the menu. */
void kam_state_mark(const kam_state_t *s, kam_list_t *list);

/* The entry that starts without a key: the marked one when KAM.INI wants
 * that, else the default of the menu. */
kam_usize kam_state_default(const kam_config_t *cfg);

/* Remember e. 1 = that is something new and has to be written. */
int kam_state_note(kam_state_t *s, const kam_entry_t *e);

#endif

#ifndef KAM_KEYS_H
#define KAM_KEYS_H

/* Keys for the password prompts of the UEFI path, with what the firmware
 * knows about Shift, AltGr and Caps Lock. */

#include "efi.h"
#include "keymap.h"

/* Wait for a key. p is all zero before the call. */
void kam_keys_wait(kam_system_table_t *st, kam_press_t *p);

#endif

#ifndef KAM_BIOS_CRYPTS_H
#define KAM_BIOS_CRYPTS_H

/* The encrypted partitions of the boot drive. */

#include "types.h"
#include "asker.h"
#include "blk.h"
#include "luks.h"
#include "memmap.h"

/* Call it for each partition before its first use. An encrypted one gets on
 * the list. When it is open, b becomes the disk inside. */
void kam_crypts_see(kam_blk_t *b);

/* 0 = no more. */
kam_luks_t *kam_crypts_get(kam_u32 number);

/* Ask for the passphrase. The free memory between 1MB and top is work space.
 * 1 = the disk is open now. */
int kam_crypts_ask(kam_luks_t *l, const kam_asker_t *asker,
                   const kam_memmap_t *map, kam_u64 top);

/* Forget the keys of the disks and what was typed, before other code gets the
 * computer. */
void kam_crypts_wipe(void);

#endif

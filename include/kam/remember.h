#ifndef KAM_REMEMBER_H
#define KAM_REMEMBER_H

/* The file \KAM\STATE of state.h on UEFI, through the firmware's driver. */

#include "efi.h"
#include "config.h"

/* Give every entry its ID and mark the remembered ones. root is the volume
 * of KAM.INI. */
void kam_remember_load(kam_boot_services_t *bs, kam_file_proto_t *root,
                       kam_list_t *list);

/* e starts now. Writes only when that is something new. */
void kam_remember_start(kam_file_proto_t *root, const kam_entry_t *e);

#endif

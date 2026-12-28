#ifndef KAM_BIOS_REMEMBER_H
#define KAM_BIOS_REMEMBER_H

/* The file STATE of state.h on BIOS: one sector of the boot drive, written
 * in place. */

#include "bios_call.h"
#include "config.h"
#include "fs.h"

/* Give every entry its ID and mark the remembered ones. base + path is the file
 * on the volume of KAM.INI. */
void kam_remember_load(const kam_disk_t *disk, kam_fs_t *fs,
                       const char *base, const char *path, kam_list_t *list);

/* e starts now. Writes only when that is something new. */
void kam_remember_start(const kam_disk_t *disk, const kam_entry_t *e);

#endif

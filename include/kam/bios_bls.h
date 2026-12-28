#ifndef KAM_BIOS_BLS_H
#define KAM_BIOS_BLS_H

#include "bls.h"
#include "fs.h"

/* Add the Linux entries (bls.h) of the volume fs. volume names it for the
 * entries, "" = the volume of KAM.INI. */
void kam_bios_bls(kam_fs_t *fs, const char *volume, kam_u32 vol,
                  kam_list_t *list);

/* Find base + path. MISSING also when that is too long for a path. */
kam_fs_status_t kam_bios_find(kam_fs_t *fs, const char *base, const char *path,
                              kam_node_t *node);

#endif

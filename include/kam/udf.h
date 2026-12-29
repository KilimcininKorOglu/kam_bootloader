#ifndef KAM_UDF_H
#define KAM_UDF_H

#include "fs.h"

#define KAM_UDF_BLOCK 2048u

/* The UDF file system of an ISO image. Not a part of kam_fs_mount, see
 * kam_iso9660_mount. MISSING = there is none. */
kam_fs_status_t kam_udf_mount(kam_fs_t *fs, kam_blk_t *b);

/* 1 = the setup disc of Windows, or another disc that starts as it does. */
int kam_udf_windows(kam_blk_t *b);

/* Make a copy of the entry of a file that is longer: behind its last block
 * follow bytes from the sector lba on. The copy (KAM_UDF_BLOCK bytes)
 * belongs at the sector file->id. */
kam_fs_status_t kam_udf_grow(kam_fs_t *fs, const kam_node_t *file, kam_u64 lba,
                             kam_u64 bytes, kam_u8 *entry);

#endif

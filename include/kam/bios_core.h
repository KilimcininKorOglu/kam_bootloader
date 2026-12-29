#ifndef KAM_BIOS_CORE_H
#define KAM_BIOS_CORE_H

/* Contract between the loader below 1MB (src/bios/load.c) and the main BIOS
 * program (src/bios/stage2_main.c). linker/bios_core.ld writes the header,
 * tools/mkstage2.py its checksum. */

#include "types.h"
#include "bios_call.h"

#define KAM_CORE_MAGIC "KAMCORE1"
#define KAM_CORE_MAX 0x1000000u /* 16MB, no real program comes near it */

typedef struct kam_core_hdr {
    kam_u8 magic[8];
    kam_u32 bytes;  /* in the file, with this header */
    kam_u32 memory; /* with the variables that are not in the file */
    kam_u32 crc;    /* CRC-32 of everything after this header */
    kam_u32 _pad[3];
} kam_core_hdr_t;

KAM_STATIC_ASSERT(sizeof(kam_core_hdr_t) == 32, core_hdr_size);

typedef struct kam_handoff {
    kam_bios_call_fn call;
    kam_u32 drive;
    const char *config_volume; /* UUID or label of the volume with KAM.INI,
                                  empty = search for it */
    const char *config_keyboard; /* its layout, for a passphrase that comes
                                    before KAM.INI. empty = US */
    kam_u64 base;              /* the program is here, up to the end of the
                                  RAM it was put in */
} kam_handoff_t;

/* The first byte after the header. */
typedef void (*kam_core_fn)(const kam_handoff_t *hand);

#endif

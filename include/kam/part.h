#ifndef KAM_PART_H
#define KAM_PART_H

/* Partitions of a disk with 512-byte sectors: GPT, or MBR with logical
 * partitions. UEFI firmware does this itself. */

#include "types.h"
#include "blk.h"

typedef struct kam_part {
    kam_u64 start; /* sectors, always inside of the disk */
    kam_u64 count;
    kam_u8 type;     /* MBR type, 0 on GPT */
    kam_u8 guid[16]; /* GPT partition type as on the disk */
} kam_part_t;

typedef struct kam_parts {
    kam_blk_t *disk;
    int gpt;
    kam_u32 index; /* next table entry */
    kam_u32 count; /* GPT: entries in the table */
    kam_u32 size;  /* GPT: bytes of one */
    kam_u64 table; /* GPT: byte address */
    kam_u64 base;  /* MBR: start of the extended partition */
    kam_u64 link;  /* MBR: next table of the logical partitions */
    kam_u32 links; /* MBR: tables read so far */
} kam_parts_t;

/* 0 = the disk has no partition table. */
int kam_parts_open(kam_parts_t *p, kam_blk_t *disk);

/* The next partition that is used and lies inside of the disk. 0 = no more. */
int kam_parts_next(kam_parts_t *p, kam_part_t *out);

#endif

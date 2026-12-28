/* KAM partition tables, from the UEFI specification (GPT, chapter 5) and
 * the classic PC layout (MBR). */

#include "kam/part.h"

#define KAM_MBR_TABLE 446u
#define KAM_MBR_ENTRY 16u
#define KAM_MBR_PRIMARY 4u
#define KAM_MBR_LINKS_MAX 128u /* logical partitions, and the end of circles */
#define KAM_MBR_GPT 0xEEu
#define KAM_GPT_ENTRIES_MAX 1024u

static int kam_is_extended(kam_u8 type) {
    return type == 0x05 || type == 0x0F || type == 0x85;
}

static int kam_inside(const kam_parts_t *p, const kam_part_t *part) {
    kam_u64 sectors = p->disk->bytes / KAM_SECTOR;
    return part->count != 0 && part->start != 0 && part->start < sectors &&
           part->count <= sectors - part->start;
}

/* ---------------- GPT ---------------- */

static int kam_gpt_header(kam_parts_t *p, kam_u64 lba) {
    static const char magic[] = "EFI PART";
    kam_u8 h[92];
    kam_u32 i;
    if (kam_blk_read(p->disk, lba * KAM_SECTOR, h, sizeof(h)))
        return 0;
    for (i = 0; i < 8; i++) {
        if (h[i] != (kam_u8)magic[i])
            return 0;
    }
    p->table = kam_le64(h + 72);
    p->count = kam_le32(h + 80);
    p->size = kam_le32(h + 84);
    if (p->table >= p->disk->bytes / KAM_SECTOR || p->size < 128 ||
        p->size > 4096 || p->count > KAM_GPT_ENTRIES_MAX)
        return 0;
    p->table *= KAM_SECTOR;
    p->gpt = 1;
    return 1;
}

static int kam_gpt_next(kam_parts_t *p, kam_part_t *out) {
    while (p->index < p->count) {
        kam_u8 e[48];
        kam_u32 i, used = 0;
        if (kam_blk_read(p->disk, p->table + (kam_u64)p->index * p->size, e,
                         sizeof(e)))
            return 0;
        p->index++;
        for (i = 0; i < 16; i++) {
            out->guid[i] = e[i];
            used |= e[i];
        }
        out->type = 0;
        out->start = kam_le64(e + 32);
        out->count = kam_le64(e + 40) - out->start + 1; /* last sector */
        if (used && kam_le64(e + 40) >= out->start && kam_inside(p, out))
            return 1;
    }
    return 0;
}

/* ---------------- MBR ---------------- */

static int kam_mbr_read(kam_parts_t *p, kam_u64 lba, kam_u8 *table) {
    kam_u8 end[2];
    return kam_blk_read(p->disk, lba * KAM_SECTOR + KAM_MBR_TABLE, table,
                        KAM_MBR_PRIMARY * KAM_MBR_ENTRY) == 0 &&
           kam_blk_read(p->disk, lba * KAM_SECTOR + 510, end, 2) == 0 &&
           end[0] == 0x55 && end[1] == 0xAA;
}

static void kam_mbr_entry(const kam_u8 *e, kam_u64 base, kam_part_t *out) {
    kam_u32 i;
    out->type = e[4];
    out->start = base + kam_le32(e + 8);
    out->count = kam_le32(e + 12);
    for (i = 0; i < 16; i++)
        out->guid[i] = 0;
}

/* The first entry of a logical table is the partition, the second one links
 * to the next table. */
static int kam_logical_next(kam_parts_t *p, kam_part_t *out) {
    while (p->link != 0 && p->links++ < KAM_MBR_LINKS_MAX) {
        kam_u8 table[KAM_MBR_PRIMARY * KAM_MBR_ENTRY];
        kam_part_t next;
        if (!kam_mbr_read(p, p->link, table))
            return 0;
        kam_mbr_entry(table, p->link, out);
        kam_mbr_entry(table + KAM_MBR_ENTRY, p->base, &next);
        p->link = kam_is_extended(next.type) ? next.start : 0;
        if (out->type != 0 && kam_inside(p, out))
            return 1;
    }
    return 0;
}

static int kam_mbr_next(kam_parts_t *p, kam_part_t *out) {
    kam_u8 table[KAM_MBR_PRIMARY * KAM_MBR_ENTRY];
    if (p->index < KAM_MBR_PRIMARY && !kam_mbr_read(p, 0, table))
        return 0;
    while (p->index < KAM_MBR_PRIMARY) {
        kam_mbr_entry(table + p->index++ * KAM_MBR_ENTRY, 0, out);
        if (kam_is_extended(out->type)) {
            p->base = out->start;
            p->link = out->start;
        } else if (out->type != 0 && kam_inside(p, out)) {
            return 1;
        }
    }
    return kam_logical_next(p, out);
}

int kam_parts_open(kam_parts_t *p, kam_blk_t *disk) {
    kam_u8 table[KAM_MBR_PRIMARY * KAM_MBR_ENTRY];
    kam_u32 i;
    p->disk = disk;
    p->gpt = 0;
    p->index = 0;
    p->base = 0;
    p->link = 0;
    p->links = 0;
    if (!kam_mbr_read(p, 0, table))
        return 0;
    for (i = 0; i < KAM_MBR_PRIMARY; i++) {
        if (table[i * KAM_MBR_ENTRY + 4] == KAM_MBR_GPT)
            return kam_gpt_header(p, 1) ||
                   kam_gpt_header(p, disk->bytes / KAM_SECTOR - 1);
    }
    return 1;
}

int kam_parts_next(kam_parts_t *p, kam_part_t *out) {
    return p->gpt ? kam_gpt_next(p, out) : kam_mbr_next(p, out);
}

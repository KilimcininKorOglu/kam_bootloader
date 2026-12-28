/* KAM PE section lookup. */

#include "kam/pe.h"
#include "kam/blk.h" /* kam_le16, kam_le32 */

#define KAM_PE_SECTION 40u
#define KAM_PE_SECTIONS_MAX 96u /* the limit of Windows for images */

int kam_pe_open(kam_pe_t *pe) {
    kam_u8 h[64];
    kam_u64 at;
    if (pe->size < sizeof(h) || pe->read(pe->ctx, 0, h, sizeof(h)) ||
        h[0] != 'M' || h[1] != 'Z')
        return 0;
    at = kam_le32(h + 60);
    if (at > pe->size - 24 || pe->read(pe->ctx, at, h, 24) ||
        kam_le32(h) != 0x00004550u)
        return 0;
    pe->sections = kam_le16(h + 6);
    pe->table = at + 24 + kam_le16(h + 20);
    return pe->sections <= KAM_PE_SECTIONS_MAX && pe->table <= pe->size &&
           pe->sections * KAM_PE_SECTION <= pe->size - pe->table;
}

/* Names have 8 bytes, a shorter one is padded with NUL. */
static int kam_pe_named(const kam_u8 *s, const char *name) {
    kam_usize i;
    for (i = 0; i < 8; i++) {
        if (s[i] != (kam_u8)name[i])
            return 0;
        if (s[i] == 0)
            return 1;
    }
    return name[8] == 0;
}

int kam_pe_section(const kam_pe_t *pe, const char *name, kam_u64 *at,
                   kam_u64 *n) {
    kam_u8 s[KAM_PE_SECTION];
    kam_u32 i;
    for (i = 0; i < pe->sections; i++) {
        if (pe->read(pe->ctx, pe->table + i * KAM_PE_SECTION, s, sizeof(s)) ||
            kam_pe_named(s, ".profile"))
            return 0;
        if (!kam_pe_named(s, name))
            continue;
        *at = kam_le32(s + 20);
        *n = kam_le32(s + 16);
        if (kam_le32(s + 8) < *n) /* without the padding */
            *n = kam_le32(s + 8);
        return *at <= pe->size && *n <= pe->size - *at;
    }
    return 0;
}

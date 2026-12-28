#ifndef KAM_MENU_H
#define KAM_MENU_H

/* Menu rules shared by the UEFI and the BIOS path. */

#include "types.h"
#include "scan.h"

/* Upper-case ASCII, everything else as it is. */
static inline kam_char16 kam_fold(kam_char16 c) {
    return (kam_char16)(c >= 'a' && c <= 'z' ? c - 32 : c);
}

static inline int kam_path_eq(const kam_char16 *a, const kam_char16 *b) {
    kam_usize i;
    for (i = 0; kam_fold(a[i]) == kam_fold(b[i]); i++) {
        if (kam_fold(a[i]) == 0)
            return 1;
    }
    return 0;
}

static inline const char *kam_kind_name(kam_entry_kind_t kind) {
    switch (kind) {
    case KAM_ENTRY_ELF:
        return " [elf]\n";
    case KAM_ENTRY_EFI:
        return " [efi]\n";
    case KAM_ENTRY_ISO:
        return " [iso]\n";
    default:
        return " [linux]\n";
    }
}

/* Entry index for a menu key, count when the key selects nothing. */
static inline kam_usize kam_menu_key(kam_char16 c, kam_usize count) {
    kam_usize sel = count;
    c = kam_fold(c);
    if (c >= '1' && c <= '9')
        sel = (kam_usize)(c - '1');
    else if (c >= 'A' && c <= 'Z')
        sel = (kam_usize)(9 + c - 'A');
    return sel < count ? sel : count;
}

#endif

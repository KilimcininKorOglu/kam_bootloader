#ifndef KAM_ENTRIES_H
#define KAM_ENTRIES_H

/* The boot entries of every source (KAM.INI, volume scan) in one list.
 * All text lives in one pool inside the list, so a long command line costs
 * nothing for the entries that have none. No allocation. */

#include "types.h"
#include "efi.h" /* kam_char16, kam_handle_t */

#define KAM_LIST_MAX 128u
#define KAM_LIST_POOL 32768u    /* 16-bit units */
#define KAM_PATH_CHARS 260u     /* with the terminator, as below */
#define KAM_LABEL_CHARS 128u
#define KAM_CMDLINE_CHARS 4096u
#define KAM_VOLUME_CHARS 64u
#define KAM_INITRD_MAX 8u       /* files of one entry */
#define KAM_ID_BYTES 16u

typedef enum kam_entry_kind {
    KAM_ENTRY_ELF,
    KAM_ENTRY_EFI,
    KAM_ENTRY_ISO,
    KAM_ENTRY_LINUX,
    KAM_ENTRY_MENU,  /* opens the submenu opens */
    KAM_ENTRY_UNLOCK /* asks for the passphrase of the disk volume */
} kam_entry_kind_t;

/* What the menu shows in front of a label, see state.h. */
typedef enum kam_mark {
    KAM_MARK_NONE,
    KAM_MARK_LAST,  /* started last */
    KAM_MARK_BEFORE /* the one before it */
} kam_mark_t;

typedef struct kam_entry {
    kam_entry_kind_t kind;
    const kam_char16 *path; /* no pointer is 0: a missing text is "" */
    const char *label;      /* UTF-8 */
    const kam_char16 *initrd; /* paths, one after another: kam_path_next */
    const char *cmdline;
    const char *volume; /* UUID or label, "" = the volume of KAM.INI */
    /* Of the entries that Linux systems write, see bls.h. */
    const char *name; /* tells the entry apart from the others */
    const char *sort_key;
    const char *machine;
    const char *version;
    kam_u32 rank; /* a lower one comes first */
    kam_handle_t dev; /* volume device handle, 0 = no such volume */
    kam_u32 vol;      /* volume tag for display (0 = ours first) */
    kam_u32 menu;     /* the menu that shows the entry, 0 = main */
    kam_u32 opens;
    int uki;      /* a kernel in one file, with its own command line */
    int recovery; /* cmdline becomes that of recovery.h at the start */
    kam_mark_t mark;
    kam_u8 id[KAM_ID_BYTES]; /* see state.h */
} kam_entry_t;

typedef struct kam_list {
    kam_entry_t entries[KAM_LIST_MAX];
    kam_usize count;
    kam_usize skipped; /* values and entries that did not fit */
    kam_usize used;    /* of pool */
    int inner;         /* Esc leaves the menu: another one is around it */
    kam_u16 pool[KAM_LIST_POOL];
} kam_list_t;

static inline kam_usize kam_strlen16(const kam_char16 *s) {
    kam_usize n = 0;
    while (s[n])
        n++;
    return n;
}

/* What a list holds, to take away later what came after it. */
typedef struct kam_list_place {
    kam_usize count;
    kam_usize skipped;
    kam_usize used;
} kam_list_place_t;

static inline kam_list_place_t kam_list_here(const kam_list_t *l) {
    kam_list_place_t p;
    p.count = l->count;
    p.skipped = l->skipped;
    p.used = l->used;
    return p;
}

void kam_list_back(kam_list_t *l, kam_list_place_t p);

/* A new entry with empty texts. 0 = the list is full (counted). */
kam_entry_t *kam_list_add(kam_list_t *l, kam_entry_kind_t kind);

/* Copy n characters into the pool. 0 = no room (counted). */
const char *kam_list_text(kam_list_t *l, const kam_u8 *s, kam_usize n);

/* The same for a path. '/' becomes '\', and a missing leading '\' is
 * added. */
const kam_char16 *kam_list_path(kam_list_t *l, const kam_char16 *s,
                                kam_usize n);

/* A list of paths: n units, each path with its terminator. */
const kam_char16 *kam_list_paths(kam_list_t *l, const kam_char16 *s,
                                 kam_usize n);

/* The path after p in such a list. The last one is empty. */
static inline const kam_char16 *kam_path_next(const kam_char16 *p) {
    return p + kam_strlen16(p) + 1;
}

#endif

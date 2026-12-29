#ifndef KAM_BLS_H
#define KAM_BLS_H

/* Boot entries that Linux systems write by themselves when a kernel comes
 * or goes: text files in loader/entries, and kernels with everything in one
 * file (UKI) in EFI/Linux.
 * https://uapi-group.org/specifications/specs/boot_loader_specification/
 *
 * The caller lists the directories. What stands in the files may come from
 * any disk that is plugged in: hostile input. */

#include "types.h"
#include "entries.h"

#define KAM_BLS_DIR "/loader/entries"
#define KAM_UKI_DIR "/EFI/Linux"
#define KAM_GRUBENV "/grub2/grubenv"
#define KAM_BLS_FILES 1024u    /* names looked at in one directory */
#define KAM_BLS_BYTES 16384u   /* of one file */
#define KAM_GRUBENV_BYTES 1024u
#define KAM_OSREL_BYTES 4096u

/* Rank of an entry of another disk, or above it. */
#define KAM_RANK_FOREIGN 2u

static inline int kam_bls_foreign(const kam_entry_t *e) {
    return e->rank >= KAM_RANK_FOREIGN;
}

/* Where the files of one volume lie. A system without a boot partition has
 * them below /boot. */
#define KAM_BLS_BASES 2u
static inline const char *kam_bls_base(kam_u32 i) {
    return i == 0 ? "" : "/boot";
}

typedef struct kam_bls_src {
    kam_list_t *list;
    const char *arch; /* "x64" or "aa64" */
    int efi;          /* EFI programs can start */
    int foreign;      /* not on the disk that KAM started from */
    kam_handle_t dev;
    const char *volume; /* stays valid as long as the list */
    kam_u32 vol;
    const kam_u8 *env; /* grubenv: values for $name in options */
    kam_usize env_size;
} kam_bls_src_t;

/* name is no hidden file and ends with the lower-case suffix. */
int kam_bls_wants(const char *name, const char *suffix);

/* Add the entry of a text file. 0 = this machine cannot start it, the list
 * has it already, or it does not fit (counted in skipped): it is never
 * started in part. */
int kam_bls_add(const kam_bls_src_t *src, const char *name, const kam_u8 *buf,
                kam_usize n);

/* Add a kernel file with the content of its .osrel and .uname sections. */
int kam_uki_add(const kam_bls_src_t *src, const char *name, const char *path,
                const kam_u8 *osrel, kam_usize osrel_n, const kam_u8 *uname,
                kam_usize uname_n);

/* Put the entries from index first on in order, the newest kernel first,
 * and give those with the same title different labels. */
void kam_bls_sort(kam_list_t *l, kam_usize first);

/* Move the entries of other disks behind everything from index first on:
 * a USB stick must not become the default. The order stays as it is. */
void kam_bls_foreign_last(kam_list_t *l, kam_usize first);

/* Order of two versions as in strcmp, by the UAPI.10 specification. */
int kam_version_cmp(const char *a, const char *b);

#endif

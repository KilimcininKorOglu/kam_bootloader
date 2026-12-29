#ifndef KAM_CONFIG_H
#define KAM_CONFIG_H

/* KAM.INI static boot configuration. Line-based, freestanding, no alloc:
 *
 *   timeout 5      # seconds, 0 = boot default immediately
 *   default 1      # 1-based entry number, or "saved": the entry that was
 *                  # started last
 *   recovery single nomodeset  # options of the recovery entries
 *   unlock 0c5e...             # UUID of an encrypted disk: ask for its
 *                              # passphrase before the menu
 *   keyboard trq   # layout for passwords, see third_party/xkeyboard-config
 *   background #102040         # colors and logo, see theme.h
 *   password_salt <text>
 *   password_hash <64 hex>  # SHA-256(salt + password), gates booting
 *
 *   [kernel]
 *   label My Kernel
 *   path \KAM\KERNEL.ELF
 *
 *   [chain]        # LoadImage/StartImage
 *   label Hello
 *   path \KAM\HELLO.EFI
 *
 *   [iso]          # started from a RAM disk (UEFI)
 *   label Test ISO
 *   path \KAM\TEST.ISO
 *
 *   [linux]        # Linux kernel with an EFI stub
 *   label Test Linux
 *   volume 15c26993-ac30-424a-9c4b-faec4434d234  # UUID or label of the
 *                  # volume that holds path and initrd, without it: ours
 *   path \KAM\VMLINUZ
 *   initrd \KAM\INITRD.IMG
 *   cmdline kam-test console=ttyS0
 *
 *   [menu]         # the entries below it go into a submenu
 *   label Older kernels
 *
 *   [main]         # and from here on into the main menu again
 *
 * The password lines are valid anywhere in the file. A password setting
 * that cannot work sets pw_error and the caller must not boot: a typing
 * mistake must not open a machine its owner wanted locked.
 *
 * Unknown sections/keys are ignored. Entries without a path are dropped,
 * and so are values that do not fit (counted in skipped).
 * Callers merge config entries first, then append scan results
 * (dedupe by path). */

#include "types.h"
#include "entries.h"
#include "recovery.h"
#include "theme.h"

#define KAM_CONFIG_MAX 32768u /* bytes of KAM.INI */
#define KAM_SALT_CHARS 64u
#define KAM_UNLOCK_MAX 8u
#define KAM_UUID_CHARS 40u

typedef struct kam_config {
    kam_list_t list;
    kam_usize timeout;
    kam_usize def; /* item of the main menu, from 0 */
    int saved;     /* the last choice comes before def */
    char recovery[KAM_RECOVERY_CHARS];
    char unlock[KAM_UNLOCK_MAX][KAM_UUID_CHARS];
    kam_usize unlocks;
    kam_u32 keyboard; /* see kam_keymap_find, 0 = not set */
    kam_theme_t theme;
    int has_pw;
    int pw_error;
    kam_u8 pw_hash[32];
    char pw_salt[KAM_SALT_CHARS];
} kam_config_t;

void kam_config_parse(const kam_u8 *buf, kam_usize size, kam_config_t *cfg);

#endif

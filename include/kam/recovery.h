#ifndef KAM_RECOVERY_H
#define KAM_RECOVERY_H

/* A second entry for every Linux kernel, in the last submenu: it starts the
 * system in its rescue mode. */

#include "types.h"
#include "entries.h"

/* What the kernel gets. "single" is the rescue mode of systemd and of the
 * older init systems, "nomodeset" keeps the screen mode of the firmware. */
#define KAM_RECOVERY_WORDS "single nomodeset"
#define KAM_RECOVERY_CHARS 128u

/* Add the submenu. uki = 1: also for kernels in one file, whose command
 * line can only be replaced without Secure Boot. */
void kam_recovery_add(kam_list_t *l, int uki);

/* The command line of a recovery entry: cmdline without the words that hide
 * messages, and with words. 0 = it does not fit. */
int kam_recovery_line(char *dst, kam_usize cap, const char *cmdline,
                      const char *words);

#endif

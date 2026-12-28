#ifndef KAM_SCREEN_H
#define KAM_SCREEN_H

/* The UEFI text console as a menu screen. */

#include "efi.h"
#include "menu.h"

/* 0 = this machine has no console that can show a menu. */
int kam_screen_open(kam_system_table_t *st, kam_screen_t *scr);

/* Give the console back: empty, normal colors, cursor at the top. */
void kam_screen_close(const kam_screen_t *scr);

#endif

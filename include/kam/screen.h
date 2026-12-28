#ifndef KAM_SCREEN_H
#define KAM_SCREEN_H

/* The UEFI text console as a menu screen. */

#include "efi.h"
#include "menu.h"
#include "bmp.h"
#include "theme.h"

/* Use these colors from now on. logo may be 0. Both must stay in memory. */
void kam_screen_theme(kam_boot_services_t *bs, const kam_theme_t *theme,
                      const kam_bmp_t *logo);

/* 0 = this machine has no console that can show a menu. */
int kam_screen_open(kam_system_table_t *st, kam_screen_t *scr);

/* Give the console back: empty, normal colors, cursor at the top. */
void kam_screen_close(const kam_screen_t *scr);

#endif

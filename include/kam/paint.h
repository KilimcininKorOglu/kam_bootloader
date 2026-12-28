#ifndef KAM_PAINT_H
#define KAM_PAINT_H

/* The menu with the exact colors and the logo of a theme, on the graphics
 * screen. The text comes from the font of the firmware (EFI_HII_FONT). The
 * text console gets every row too, for a serial line, and the picture goes
 * over what it drew. */

#include "efi.h"
#include "bmp.h"
#include "menu.h"
#include "theme.h"

/* Prepare the picture. logo may be 0. Returns 0 when the machine has no
 * graphics screen or no font: the text console is all there is then. */
int kam_paint_init(kam_boot_services_t *bs, const kam_theme_t *theme,
                   const kam_bmp_t *logo);

/* Limit the size of the menu to what the picture has room for. */
void kam_paint_size(kam_u32 *cols, kam_u32 *rows);

/* An empty menu. The screen changes with the next kam_paint_show. */
void kam_paint_clear(void);
void kam_paint_row(kam_u32 row, const kam_char16 *line, int selected);
void kam_paint_cursor(kam_u32 row, kam_u32 col, int on);

/* Bring the changes to the screen. */
void kam_paint_show(void);

/* Black, for the text console. */
void kam_paint_end(void);

#endif

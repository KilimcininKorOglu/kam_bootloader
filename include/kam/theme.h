#ifndef KAM_THEME_H
#define KAM_THEME_H

/* Colors and logo of the menu, from KAM.INI:
 *
 *   background #102040
 *   text #ffffff
 *   selected_background #ff8000
 *   selected_text #000000
 *   logo \KAM\LOGO.BMP
 *
 * What is missing follows from the rest: a text that can be read on the
 * background, and the two swapped for the selected line. */

#include "types.h"
#include "efi.h" /* kam_char16 */
#include "text.h"

typedef enum kam_color {
    KAM_COLOR_BACK,
    KAM_COLOR_TEXT,
    KAM_COLOR_SEL_BACK,
    KAM_COLOR_SEL_TEXT,
    KAM_COLORS
} kam_color_t;

typedef struct kam_theme {
    int used;                      /* KAM.INI has a color or a logo */
    int set[KAM_COLORS];
    kam_u32 color[KAM_COLORS];     /* 0xRRGGBB */
    const kam_char16 *logo;        /* on the volume of KAM.INI, may be 0 */
} kam_theme_t;

typedef enum kam_theme_result {
    KAM_THEME_OTHER, /* not a key of the theme */
    KAM_THEME_OK,
    KAM_THEME_BAD /* no color: "#" and six hex digits */
} kam_theme_result_t;

kam_theme_result_t kam_theme_key(kam_theme_t *t, kam_text_t key,
                                 kam_text_t val);

/* Fill in the colors that KAM.INI left out. */
void kam_theme_finish(kam_theme_t *t);

/* The nearest colors of a text screen: bits 0..3 text, 4..6 background. The
 * PC text page and the UEFI console use the same numbers. Without a theme
 * light gray on black. The two are never the same color. */
kam_u8 kam_theme_attr(const kam_theme_t *t, int selected);

#endif

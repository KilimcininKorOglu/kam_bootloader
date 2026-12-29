#ifndef KAM_KEYMAP_H
#define KAM_KEYMAP_H

/* The keyboard layout of the password prompts. Firmware reports every key as
 * if the keyboard were a US one, so KAM finds out which key it was and looks
 * the character up in the layout of the user. */

#include "types.h"
#include "text.h"

#define KAM_KEY_TAB 0x09u

#define KAM_MOD_SHIFT 1u
#define KAM_MOD_ALTGR 2u
#define KAM_MOD_CAPS 4u

/* One key as the firmware reports it. */
typedef struct kam_press {
    kam_u32 key;  /* US character, KAM_KEY_* of menu.h, or 0 */
    kam_u8 code;  /* scan code, 0 = the firmware does not tell */
    kam_u8 mods;  /* KAM_MOD_* */
    kam_u8 plain; /* key is the character already: a serial line */
} kam_press_t;

/* All zero is the US layout. */
typedef struct kam_keymap {
    kam_u32 layout;
    kam_u16 dead; /* a dead key that waits for the next one */
    kam_u8 chosen; /* the user took this layout at the prompt */
} kam_keymap_t;

/* The number of a layout from its name in KAM.INI, plus one. 0 = unknown. */
kam_u32 kam_keymap_find(kam_text_t name);

/* Take the layout that kam_keymap_find returned. 0 changes nothing, and
 * neither does a call after the user chose one. */
void kam_keymap_use(kam_keymap_t *m, kam_u32 found);

/* The user asks for the next layout. */
void kam_keymap_next(kam_keymap_t *m);

/* The name for the screen. */
const char *kam_keymap_title(const kam_keymap_t *m);

/* The character that was typed, or a KAM_KEY_* of menu.h. 0 = none, or not
 * yet. */
kam_u32 kam_keymap_char(kam_keymap_t *m, const kam_press_t *p);

#endif

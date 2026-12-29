#ifndef KAM_LAYOUTS_H
#define KAM_LAYOUTS_H

/* Keyboard layouts, see layouts.c. */

#define KAM_LAYOUT_KEYS 48
/* Characters from here on are dead keys: they wait for the next key. */
#define KAM_LAYOUT_DEAD 0xF8F0

/* The name in KAM.INI and the one on the screen. The first layout is US. */
extern const char *const kam_layout_names[][2];
extern const unsigned kam_layout_count;

/* The scan code of each key. */
extern const unsigned char kam_layout_codes[KAM_LAYOUT_KEYS];

/* The characters of a key: alone, with Shift, with AltGr, with both. */
extern const unsigned short kam_layout_chars[][KAM_LAYOUT_KEYS][4];

/* Caps Lock works as Shift: bit 0 without AltGr, bit 1 with it. */
extern const unsigned char kam_layout_caps[][KAM_LAYOUT_KEYS];

/* Dead key, next character, result. */
extern const unsigned short kam_layout_joined[][3];
extern const unsigned kam_layout_joins;

#endif

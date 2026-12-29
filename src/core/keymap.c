/* KAM: keyboard layouts, see keymap.h. */

#include "kam/keymap.h"
#include "kam/menu.h" /* keys */
#include "layouts.h"  /* third_party/xkeyboard-config */

#define KAM_NO_KEY KAM_LAYOUT_KEYS

/* ---------------- choice of the layout ---------------- */

kam_u32 kam_keymap_find(kam_text_t name) {
    kam_u32 i;
    for (i = 0; i < kam_layout_count; i++) {
        if (kam_word_eq(name, kam_layout_names[i][0]))
            return i + 1;
    }
    return 0;
}

void kam_keymap_use(kam_keymap_t *m, kam_u32 found) {
    if (found != 0 && found <= kam_layout_count && !m->chosen)
        m->layout = found - 1;
}

void kam_keymap_next(kam_keymap_t *m) {
    m->layout = (m->layout + 1) % kam_layout_count;
    m->dead = 0;
    m->chosen = 1;
}

const char *kam_keymap_title(const kam_keymap_t *m) {
    return kam_layout_names[m->layout][1];
}

/* ---------------- which key ---------------- */

static kam_u32 kam_find_code(kam_u8 code) {
    kam_u32 i;
    for (i = 0; i < KAM_LAYOUT_KEYS && kam_layout_codes[i] != code; i++) {
    }
    return i;
}

/* The key with a US character. The last one, beside the left Shift key, is
 * not on US keyboards: its characters belong to other keys there. */
static kam_u32 kam_find_us(kam_u32 key) {
    kam_u32 i;
    for (i = 0; i + 1 < KAM_LAYOUT_KEYS; i++) {
        if (kam_layout_chars[0][i][0] == key || kam_layout_chars[0][i][1] == key)
            return i;
    }
    return KAM_NO_KEY;
}

static int kam_caps_now(kam_u32 layout, kam_u32 at, kam_u8 mods) {
    kam_u32 half = mods & KAM_MOD_ALTGR ? 2u : 1u;
    return (mods & KAM_MOD_CAPS) && (kam_layout_caps[layout][at] & half);
}

/* The character tells about Shift what the state of the keyboard cannot: how
 * it was when the key went down. */
static kam_u8 kam_real_shift(const kam_press_t *p, kam_u32 at) {
    const unsigned short *us = kam_layout_chars[0][at];
    int shift;
    if (p->key != us[0] && p->key != us[1])
        return p->mods;
    shift = p->key == us[1];
    if (kam_caps_now(0, at, (kam_u8)(p->mods & ~KAM_MOD_ALTGR)))
        shift = !shift;
    return (kam_u8)((p->mods & ~KAM_MOD_SHIFT) | (shift ? KAM_MOD_SHIFT : 0));
}

/* ---------------- which character ---------------- */

static kam_u32 kam_look_up(kam_u32 layout, kam_u32 at, kam_u8 mods) {
    kam_u32 level = mods & KAM_MOD_SHIFT ? 1u : 0u;
    if (kam_caps_now(layout, at, mods))
        level ^= 1u;
    if (mods & KAM_MOD_ALTGR)
        level |= 2u;
    return kam_layout_chars[layout][at][level];
}

static int kam_is_char(kam_u32 key) {
    return key >= 0x20 && key != 0x7F && (key < 0x100 || key > KAM_KEY_DELETE);
}

/* A dead key waits, and the next character joins it. Two that do not join
 * give nothing. */
static kam_u32 kam_join(kam_keymap_t *m, kam_u32 key) {
    kam_u16 dead = m->dead;
    kam_u32 i;
    m->dead = 0;
    if (!dead && key < KAM_LAYOUT_DEAD)
        return key;
    if (!dead) {
        m->dead = (kam_u16)key;
        return 0;
    }
    for (i = 0; i < kam_layout_joins; i++) {
        if (kam_layout_joined[i][0] == dead && kam_layout_joined[i][1] == key)
            return kam_layout_joined[i][2];
    }
    return 0;
}

kam_u32 kam_keymap_char(kam_keymap_t *m, const kam_press_t *p) {
    kam_u32 at, key = p->key;
    if (m->layout == 0 || p->plain)
        return key;
    at = p->code ? kam_find_code(p->code) : kam_find_us(key);
    if (at != KAM_NO_KEY)
        key = kam_look_up(m->layout, at, kam_real_shift(p, at));
    if (key == 0)
        return 0;
    if (kam_is_char(key))
        return kam_join(m, key);
    if (key == KAM_KEY_BACKSPACE && m->dead)
        key = 0; /* only the dead key goes away */
    m->dead = 0;
    return key;
}

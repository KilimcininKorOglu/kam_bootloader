/* KAM: colors of the menu, see theme.h. */

#include "kam/theme.h"

#define KAM_BLACK 0x000000u
#define KAM_WHITE 0xFFFFFFu
#define KAM_GRAY 0xAAAAAAu
#define KAM_ATTR_BLACK 0u
#define KAM_ATTR_WHITE 15u
#define KAM_BACK_COLORS 8u /* a text screen has no bright backgrounds */

/* The palette of a PC text screen. */
static const kam_u32 kam_palette[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA,
    0xAA5500, 0xAAAAAA, 0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
    0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF};

static int kam_hex_digit(kam_u8 c, kam_u32 *v) {
    kam_u8 low = kam_lower(c);
    kam_u32 d;
    if (kam_is_digit(c))
        d = (kam_u32)(c - '0');
    else if (low >= 'a' && low <= 'f')
        d = (kam_u32)(low - 'a') + 10;
    else
        return 0;
    *v = *v << 4 | d;
    return 1;
}

static int kam_parse_color(kam_text_t t, kam_u32 *out) {
    kam_u32 v = 0;
    kam_usize i;
    if (t.n != 7 || t.p[0] != '#')
        return 0;
    for (i = 1; i < 7; i++) {
        if (!kam_hex_digit(t.p[i], &v))
            return 0;
    }
    *out = v;
    return 1;
}

kam_theme_result_t kam_theme_key(kam_theme_t *t, kam_text_t key,
                                 kam_text_t val) {
    static const char names[KAM_COLORS][20] = {
        "background", "text", "selected_background", "selected_text"};
    kam_u32 i;
    for (i = 0; i < KAM_COLORS && !kam_word_eq(key, names[i]); i++) {
    }
    if (i == KAM_COLORS)
        return KAM_THEME_OTHER;
    if (!kam_parse_color(val, &t->color[i]))
        return KAM_THEME_BAD;
    t->set[i] = 1;
    t->used = 1;
    return KAM_THEME_OK;
}

static int kam_part(kam_u32 color, kam_u32 shift) {
    return (int)(color >> shift & 0xFFu);
}

/* Is the color bright for the eye? The weights are those of ITU-R BT.601. */
static int kam_bright(kam_u32 c) {
    return kam_part(c, 16) * 299 + kam_part(c, 8) * 587 +
               kam_part(c, 0) * 114 >=
           128 * 1000;
}

void kam_theme_finish(kam_theme_t *t) {
    if (!t->set[KAM_COLOR_BACK])
        t->color[KAM_COLOR_BACK] = KAM_BLACK;
    if (!t->set[KAM_COLOR_TEXT])
        t->color[KAM_COLOR_TEXT] =
            !t->set[KAM_COLOR_BACK]               ? KAM_GRAY
            : kam_bright(t->color[KAM_COLOR_BACK]) ? KAM_BLACK
                                                   : KAM_WHITE;
    if (!t->set[KAM_COLOR_SEL_BACK])
        t->color[KAM_COLOR_SEL_BACK] = t->color[KAM_COLOR_TEXT];
    if (!t->set[KAM_COLOR_SEL_TEXT])
        t->color[KAM_COLOR_SEL_TEXT] =
            !t->set[KAM_COLOR_SEL_BACK] ? t->color[KAM_COLOR_BACK]
            : kam_bright(t->color[KAM_COLOR_SEL_BACK]) ? KAM_BLACK
                                                       : KAM_WHITE;
}

static kam_u32 kam_nearest(kam_u32 color, kam_u32 count) {
    kam_u32 best = 0, i;
    int least = 0x7FFFFFFF;
    for (i = 0; i < count; i++) {
        int r = kam_part(color, 16) - kam_part(kam_palette[i], 16);
        int g = kam_part(color, 8) - kam_part(kam_palette[i], 8);
        int b = kam_part(color, 0) - kam_part(kam_palette[i], 0);
        int far = r * r + g * g + b * b;
        if (far < least) {
            least = far;
            best = i;
        }
    }
    return best;
}

kam_u8 kam_theme_attr(const kam_theme_t *t, int selected) {
    kam_u32 back, text;
    if (!t->used)
        return selected ? 0x70u : 0x07u;
    back = kam_nearest(
        t->color[selected ? KAM_COLOR_SEL_BACK : KAM_COLOR_BACK],
        KAM_BACK_COLORS);
    text = kam_nearest(
        t->color[selected ? KAM_COLOR_SEL_TEXT : KAM_COLOR_TEXT], 16);
    if (text == back) /* two close colors became one */
        text = kam_bright(kam_palette[back]) ? KAM_ATTR_BLACK
                                             : KAM_ATTR_WHITE;
    return (kam_u8)(back << 4 | text);
}

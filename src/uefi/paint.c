/* KAM: the menu on the graphics screen, see paint.h. */

#include "kam/paint.h"

/* A character of the system font, EFI_GLYPH_WIDTH and EFI_GLYPH_HEIGHT. */
#define KAM_CELL_W 8u
#define KAM_CELL_H 19u
#define KAM_PAINT_COLS 100u /* wider lines are hard to read */
#define KAM_PAINT_ROWS 32u
#define KAM_PAINT_MIN_COLS 44u
#define KAM_PAINT_MARGIN 4u /* columns, both sides together */
#define KAM_PAINT_MIN_ROWS 10u
#define KAM_LOGO_GAP 19u /* below the logo */
#define KAM_CURSOR_PIXELS (2u * KAM_CELL_W)
#define KAM_BAR_PAD 8u   /* the selected row starts before its text */
#define KAM_SIDE_MAX 16384u

/* System font, size and style, but the colors given here. */
#define KAM_FONT_SYSTEM 7u
#define KAM_OUT_CLIP 1u
#define KAM_OUT_NO_BREAK 0x40u

typedef struct kam_font_look {
    kam_u32 text; /* blue, green, red, 0: 0xRRGGBB in memory order */
    kam_u32 back;
    kam_u32 mask;
    kam_u32 style;
    kam_u16 size;
    kam_char16 name[1];
} kam_font_look_t;

typedef struct kam_image_out {
    kam_u16 w;
    kam_u16 h;
    kam_u32 *pixels;
} kam_image_out_t;

KAM_STATIC_ASSERT(sizeof(kam_font_look_t) == 20, font_look_size);
KAM_STATIC_ASSERT(sizeof(kam_image_out_t) == 16, image_out_size);

typedef struct kam_hii_font {
    kam_status_t (*string_to_image)(const struct kam_hii_font *self,
                                    kam_u32 flags, const kam_char16 *text,
                                    const kam_font_look_t *look,
                                    kam_image_out_t **image, kam_usize x,
                                    kam_usize y, void *rows,
                                    kam_usize *row_count, kam_usize *columns);
} kam_hii_font_t;

static const kam_guid_t KAM_GUID_HII_FONT = {
    0xE9CA4775, 0x8657, 0x47FC,
    {0x97, 0xE7, 0x7E, 0xD6, 0x5A, 0x08, 0x43, 0x24}};

static struct {
    kam_gop_t *gop;
    kam_hii_font_t *font;
    kam_image_out_t image; /* the whole screen */
    const kam_theme_t *theme;
    const kam_bmp_t *logo;
    kam_u32 x, y; /* the first character of the menu */
    kam_u32 pad;
    kam_u32 cols, rows;
    kam_u32 cursor_row, cursor_col;
    int cursor_on;
    int changed;
} kam_paint;

static void kam_box(kam_u32 x, kam_u32 y, kam_u32 w, kam_u32 h,
                    kam_u32 color) {
    kam_u32 i, k;
    for (k = 0; k < h; k++) {
        kam_u32 *line = kam_paint.image.pixels +
                        (kam_usize)(y + k) * kam_paint.image.w + x;
        for (i = 0; i < w; i++)
            line[i] = color;
    }
}

static void kam_draw_logo(void) {
    const kam_bmp_t *b = kam_paint.logo;
    kam_u32 left, top, x, y;
    if (!b)
        return;
    left = (kam_paint.image.w - b->w) / 2;
    top = kam_paint.y - KAM_LOGO_GAP - b->h;
    for (y = 0; y < b->h; y++) {
        for (x = 0; x < b->w; x++)
            kam_paint.image
                .pixels[(kam_usize)(top + y) * kam_paint.image.w + left + x] =
                kam_bmp_at(b, x, y);
    }
}

/* Rows of text below a logo of this height, at most want. */
static kam_u32 kam_rows_below(kam_u32 logo, kam_u32 want) {
    kam_u32 rows = logo >= kam_paint.image.h
                       ? 0
                       : (kam_paint.image.h - logo) / KAM_CELL_H;
    return rows < want ? rows : want;
}

/* The screen as it is now: the mode belongs to the text console. */
static int kam_measure_screen(const kam_gop_t *gop) {
    const kam_gop_info_t *info;
    if (!gop->blt || !gop->mode || !gop->mode->info)
        return 0;
    info = gop->mode->info;
    if (info->w > KAM_SIDE_MAX || info->h > KAM_SIDE_MAX)
        return 0;
    kam_paint.image.w = (kam_u16)info->w;
    kam_paint.image.h = (kam_u16)info->h;
    return info->w >= KAM_PAINT_MIN_COLS * KAM_CELL_W &&
           info->h >= KAM_PAINT_MIN_ROWS * KAM_CELL_H;
}

/* The console of the firmware has a screen that stands for all monitors.
 * The first screen of the machine is one of them. */
static void *kam_find_gop(kam_system_table_t *st) {
    void *gop = 0;
    if (!KAM_EFI_ERROR(st->boot->handle_proto(st->console_out_handle,
                                              &KAM_GUID_GOP, &gop)) &&
        gop && kam_measure_screen((kam_gop_t *)gop))
        return gop;
    gop = 0;
    if (KAM_EFI_ERROR(st->boot->locateproto(&KAM_GUID_GOP, 0, &gop)))
        return 0;
    return gop;
}

static int kam_find_screen(kam_system_table_t *st) {
    void *gop = kam_find_gop(st), *font = 0;
    kam_boot_services_t *bs = st->boot;
    if (!gop ||
        KAM_EFI_ERROR(bs->locateproto(&KAM_GUID_HII_FONT, 0, &font)) || !font)
        return 0;
    kam_paint.gop = (kam_gop_t *)gop;
    kam_paint.font = (kam_hii_font_t *)font;
    return kam_measure_screen(kam_paint.gop);
}

int kam_paint_init(kam_system_table_t *st, const kam_theme_t *theme,
                   const kam_bmp_t *logo) {
    void *pixels = 0;
    kam_paint.theme = theme;
    if (!kam_find_screen(st) ||
        KAM_EFI_ERROR(st->boot->alloc_pool(
            KAM_EFI_BOOT_DATA,
            (kam_usize)kam_paint.image.w * kam_paint.image.h * 4, &pixels)))
        return 0;
    kam_paint.image.pixels = (kam_u32 *)pixels;
    if (logo && logo->w <= kam_paint.image.w &&
        kam_rows_below(logo->h + KAM_LOGO_GAP, KAM_PAINT_ROWS) >=
            KAM_PAINT_MIN_ROWS)
        kam_paint.logo = logo;
    return 1;
}

void kam_paint_size(kam_u32 *cols, kam_u32 *rows) {
    kam_u32 logo = kam_paint.logo ? kam_paint.logo->h + KAM_LOGO_GAP : 0;
    kam_u32 wide = kam_paint.image.w / KAM_CELL_W - KAM_PAINT_MARGIN;
    if (*cols > wide)
        *cols = wide;
    if (*cols > KAM_PAINT_COLS)
        *cols = KAM_PAINT_COLS;
    if (*rows > KAM_PAINT_ROWS)
        *rows = KAM_PAINT_ROWS;
    *rows = kam_rows_below(logo, *rows);
    kam_paint.cols = *cols;
    kam_paint.rows = *rows;
    kam_paint.x = (kam_paint.image.w - *cols * KAM_CELL_W) / 2;
    kam_paint.pad = kam_paint.x < KAM_BAR_PAD ? kam_paint.x : KAM_BAR_PAD;
    kam_paint.y =
        logo + (kam_paint.image.h - logo - *rows * KAM_CELL_H) / 2;
}

void kam_paint_clear(void) {
    kam_box(0, 0, kam_paint.image.w, kam_paint.image.h,
            kam_paint.theme->color[KAM_COLOR_BACK]);
    kam_draw_logo();
    kam_paint.changed = 1;
}

/* The box first: a font may leave gaps, and a line may be short. */
void kam_paint_row(kam_u32 row, const kam_char16 *line, int selected) {
    const kam_u32 *color = kam_paint.theme->color;
    kam_u32 back = color[selected ? KAM_COLOR_SEL_BACK : KAM_COLOR_BACK];
    kam_u32 y = kam_paint.y + row * KAM_CELL_H;
    kam_font_look_t look = {0, 0, KAM_FONT_SYSTEM, 0, 0, {0}};
    kam_image_out_t *image = &kam_paint.image;
    kam_char16 cut[KAM_PAINT_COLS + 1];
    kam_u32 i;
    if (row >= kam_paint.rows)
        return;
    for (i = 0; i < kam_paint.cols && line[i]; i++)
        cut[i] = line[i];
    cut[i] = 0;
    kam_box(kam_paint.x - kam_paint.pad, y,
            kam_paint.cols * KAM_CELL_W + 2 * kam_paint.pad, KAM_CELL_H, back);
    look.text = color[selected ? KAM_COLOR_SEL_TEXT : KAM_COLOR_TEXT];
    look.back = back;
    if (i > 0)
        kam_paint.font->string_to_image(
            kam_paint.font, KAM_OUT_CLIP | KAM_OUT_NO_BREAK, cut, &look,
            &image, kam_paint.x, y, 0, 0, 0);
    kam_paint.changed = 1;
}

void kam_paint_cursor(kam_u32 row, kam_u32 col, int on) {
    kam_paint.cursor_on =
        on && row < kam_paint.rows && col < kam_paint.cols;
    kam_paint.cursor_row = row;
    kam_paint.cursor_col = col;
    kam_paint.changed = 1;
}

/* The line under the character at the cursor: put it into the picture, or
 * take it out again. */
static void kam_swap_cursor(kam_u32 *saved) {
    kam_u32 left = kam_paint.x + kam_paint.cursor_col * KAM_CELL_W;
    kam_u32 top = kam_paint.y + (kam_paint.cursor_row + 1) * KAM_CELL_H - 3;
    kam_u32 i;
    if (!kam_paint.cursor_on)
        return;
    for (i = 0; i < KAM_CURSOR_PIXELS; i++) {
        kam_u32 *p = kam_paint.image.pixels +
                     (kam_usize)(top + i / KAM_CELL_W) * kam_paint.image.w +
                     left + i % KAM_CELL_W;
        kam_u32 old = *p;
        *p = saved[i];
        saved[i] = old;
    }
}

void kam_paint_show(void) {
    kam_u32 cursor[KAM_CURSOR_PIXELS];
    kam_u32 i;
    if (!kam_paint.changed)
        return;
    kam_paint.changed = 0;
    for (i = 0; i < KAM_CURSOR_PIXELS; i++)
        cursor[i] = kam_paint.theme->color[KAM_COLOR_TEXT];
    kam_swap_cursor(cursor);
    kam_paint.gop->blt(kam_paint.gop, kam_paint.image.pixels,
                       KAM_BLT_TO_SCREEN, 0, 0, 0, 0, kam_paint.image.w,
                       kam_paint.image.h, 0);
    kam_swap_cursor(cursor);
}

void kam_paint_end(void) {
    kam_u32 black = 0;
    kam_paint.changed = 0;
    kam_paint.gop->blt(kam_paint.gop, &black, KAM_BLT_FILL, 0, 0, 0, 0,
                       kam_paint.image.w, kam_paint.image.h, 0);
}

/* KAM menu screen on the UEFI text console. */

#include "kam/screen.h"
#include "kam/paint.h"

#define KAM_ATTR_TEXT 0x07u /* light gray on black */
#define KAM_TICK_US 50000u
#define KAM_TICKS_PER_SECOND 20u
#define KAM_MIN_COLS 40u
#define KAM_MIN_ROWS 10u

static kam_u32 kam_ticks;
static kam_u8 kam_attr[2] = {KAM_ATTR_TEXT, 0x70}; /* 1: the selected row */
static int kam_painted; /* the graphics screen shows the menu too */

void kam_screen_theme(kam_boot_services_t *bs, const kam_theme_t *theme,
                      const kam_bmp_t *logo) {
    kam_attr[0] = kam_theme_attr(theme, 0);
    kam_attr[1] = kam_theme_attr(theme, 1);
    kam_painted = kam_paint_init(bs, theme, logo);
}

/* EFI_SIMPLE_TEXT_INPUT scan codes 1..10. */
static const kam_u16 kam_scan_keys[] = {
    0,           KAM_KEY_UP,   KAM_KEY_DOWN, KAM_KEY_RIGHT,
    KAM_KEY_LEFT, KAM_KEY_HOME, KAM_KEY_END, 0,
    KAM_KEY_DELETE, KAM_KEY_PGUP, KAM_KEY_PGDN};

#define KAM_SCAN_KEYS (sizeof(kam_scan_keys) / sizeof(kam_scan_keys[0]))
#define KAM_SCAN_ESC 0x17u

static kam_simple_text_out_t *kam_out(void *ctx) {
    return ((kam_system_table_t *)ctx)->con_out;
}

static void kam_screen_clear(void *ctx) {
    kam_simple_text_out_t *out = kam_out(ctx);
    out->set_attribute(out, kam_attr[0]);
    out->clear_screen(out);
    if (out->enable_cursor)
        out->enable_cursor(out, 0);
    if (kam_painted)
        kam_paint_clear();
}

/* The rest of the row is filled with spaces, except for the last column:
 * a character there moves the cursor to the next row. */
static void kam_screen_print(void *ctx, kam_u32 row, const kam_char16 *line,
                             int selected) {
    kam_simple_text_out_t *out = kam_out(ctx);
    kam_char16 full[KAM_LINE_MAX + 1];
    kam_usize cols = 0, rows = 0, i = 0;
    out->query_mode(out, (kam_usize)out->mode->mode, &cols, &rows);
    if (cols > KAM_LINE_MAX)
        cols = KAM_LINE_MAX;
    for (; line[i] && i + 1 < cols; i++)
        full[i] = line[i];
    for (; i + 1 < cols; i++)
        full[i] = ' ';
    full[i] = 0;
    out->set_cursor(out, 0, row);
    out->set_attribute(out, kam_attr[selected != 0]);
    out->output_string(out, full);
    if (kam_painted)
        kam_paint_row(row, line, selected);
}

static void kam_screen_cursor(void *ctx, kam_u32 row, kam_u32 col, int on) {
    kam_simple_text_out_t *out = kam_out(ctx);
    if (on)
        out->set_cursor(out, col, row);
    if (out->enable_cursor)
        out->enable_cursor(out, (kam_u8)on);
    if (kam_painted)
        kam_paint_cursor(row, col, on);
}

static kam_u32 kam_screen_key(void *ctx) {
    kam_text_in_t *in = ((kam_system_table_t *)ctx)->con_in;
    kam_key_t key;
    if (in->read_key(in, &key) != KAM_EFI_SUCCESS)
        return 0;
    if (key.unicode)
        return key.unicode;
    if (key.scan == KAM_SCAN_ESC)
        return KAM_KEY_ESC;
    return key.scan < KAM_SCAN_KEYS ? kam_scan_keys[key.scan] : 0;
}

static int kam_screen_tick(void *ctx) {
    if (kam_painted)
        kam_paint_show();
    ((kam_system_table_t *)ctx)->boot->stall(KAM_TICK_US);
    return ++kam_ticks % KAM_TICKS_PER_SECOND == 0;
}

static int kam_can_draw(const kam_simple_text_out_t *out) {
    return out && out->output_string && out->query_mode &&
           out->set_attribute && out->clear_screen && out->set_cursor &&
           out->mode && out->mode->mode >= 0;
}

int kam_screen_open(kam_system_table_t *st, kam_screen_t *scr) {
    kam_simple_text_out_t *out = st->con_out;
    kam_usize cols = 0, rows = 0;
    if (!st->con_in || !st->con_in->read_key || !st->boot->stall ||
        !kam_can_draw(out) ||
        KAM_EFI_ERROR(out->query_mode(out, (kam_usize)out->mode->mode, &cols,
                                      &rows)) ||
        cols < KAM_MIN_COLS || rows < KAM_MIN_ROWS)
        return 0;
    kam_ticks = 0;
    scr->ctx = st;
    scr->cols = (kam_u32)cols;
    scr->rows = (kam_u32)rows;
    if (kam_painted)
        kam_paint_size(&scr->cols, &scr->rows);
    scr->clear = kam_screen_clear;
    scr->print = kam_screen_print;
    scr->key = kam_screen_key;
    scr->tick = kam_screen_tick;
    scr->cursor = kam_screen_cursor;
    return 1;
}

void kam_screen_close(const kam_screen_t *scr) {
    kam_simple_text_out_t *out = kam_out(scr->ctx);
    if (kam_painted)
        kam_paint_end();
    out->set_attribute(out, KAM_ATTR_TEXT);
    out->clear_screen(out);
    if (out->enable_cursor)
        out->enable_cursor(out, 1);
}

/* KAM menu screen on the UEFI console: text, or a picture with a theme. */

#include "kam/screen.h"
#include "kam/paint.h"

#define KAM_ATTR_TEXT 0x07u /* light gray on black */
#define KAM_TICK_US 50000u
#define KAM_TICKS_PER_SECOND 20u
#define KAM_MIN_COLS 40u
#define KAM_MIN_ROWS 10u
#define KAM_OUTS_MAX 8u

static kam_u32 kam_ticks;
static kam_u8 kam_attr[2] = {KAM_ATTR_TEXT, 0x70}; /* 1: the selected row */
static int kam_painted; /* the graphics screen shows the menu */

/* The consoles that get the menu as text: the one of the firmware, which
 * stands for all of them. With a picture on the screen only those without a
 * screen, such as a serial line. Text under the picture would flicker. */
static kam_simple_text_out_t *kam_outs[KAM_OUTS_MAX];
static kam_usize kam_out_count;

static int kam_can_draw(const kam_simple_text_out_t *out) {
    return out && out->output_string && out->query_mode &&
           out->set_attribute && out->clear_screen && out->set_cursor &&
           out->mode && out->mode->mode >= 0;
}

/* con_out and con_err pass everything on to several consoles. */
static void kam_add_out(kam_system_table_t *st, kam_handle_t h) {
    void *text = 0, *gop = 0;
    if (KAM_EFI_ERROR(st->boot->handle_proto(h, &KAM_GUID_TEXT_OUT, &text)) ||
        text == st->con_out || text == st->con_err ||
        !KAM_EFI_ERROR(st->boot->handle_proto(h, &KAM_GUID_GOP, &gop)) ||
        !kam_can_draw((kam_simple_text_out_t *)text) ||
        kam_out_count == KAM_OUTS_MAX)
        return;
    kam_outs[kam_out_count++] = (kam_simple_text_out_t *)text;
}

static void kam_find_outs(kam_system_table_t *st) {
    kam_handle_t *handles = 0;
    kam_usize n = 0, i;
    kam_out_count = 0;
    if (!kam_painted) {
        kam_outs[kam_out_count++] = st->con_out;
        return;
    }
    if (KAM_EFI_ERROR(st->boot->locatehandlebuf(
            KAM_BY_PROTOCOL, &KAM_GUID_TEXT_OUT, 0, &n, &handles)))
        return;
    for (i = 0; i < n; i++)
        kam_add_out(st, handles[i]);
    st->boot->free_pool(handles);
}

void kam_screen_theme(kam_system_table_t *st, const kam_theme_t *theme,
                      const kam_bmp_t *logo) {
    kam_attr[0] = kam_theme_attr(theme, 0);
    kam_attr[1] = kam_theme_attr(theme, 1);
    kam_painted = kam_paint_init(st, theme, logo);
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

static void kam_show_cursor(kam_simple_text_out_t *out, int on) {
    if (out->enable_cursor)
        out->enable_cursor(out, (kam_u8)on);
}

static void kam_screen_clear(void *ctx) {
    kam_usize i;
    kam_show_cursor(kam_out(ctx), 0);
    for (i = 0; i < kam_out_count; i++) {
        kam_simple_text_out_t *out = kam_outs[i];
        out->set_attribute(out, kam_attr[0]);
        out->clear_screen(out);
        kam_show_cursor(out, 0);
    }
    if (kam_painted)
        kam_paint_clear();
}

/* The rest of the row is filled with spaces, except for the last column:
 * a character there moves the cursor to the next row. */
static void kam_print_row(kam_simple_text_out_t *out, kam_u32 row,
                          const kam_char16 *line, int selected) {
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
}

static void kam_screen_print(void *ctx, kam_u32 row, const kam_char16 *line,
                             int selected) {
    kam_usize i;
    (void)ctx;
    for (i = 0; i < kam_out_count; i++)
        kam_print_row(kam_outs[i], row, line, selected);
    if (kam_painted)
        kam_paint_row(row, line, selected);
}

static void kam_screen_cursor(void *ctx, kam_u32 row, kam_u32 col, int on) {
    kam_usize i;
    (void)ctx;
    for (i = 0; i < kam_out_count; i++) {
        if (on)
            kam_outs[i]->set_cursor(kam_outs[i], col, row);
        kam_show_cursor(kam_outs[i], on);
    }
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

/* The menu must fit on every console that shows it. */
static void kam_fit(kam_screen_t *scr) {
    kam_usize i;
    for (i = 0; i < kam_out_count; i++) {
        kam_simple_text_out_t *out = kam_outs[i];
        kam_usize cols = 0, rows = 0;
        if (KAM_EFI_ERROR(out->query_mode(out, (kam_usize)out->mode->mode,
                                          &cols, &rows)))
            continue;
        if (cols >= KAM_MIN_COLS && cols < scr->cols)
            scr->cols = (kam_u32)cols;
        if (rows >= KAM_MIN_ROWS && rows < scr->rows)
            scr->rows = (kam_u32)rows;
    }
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
    kam_find_outs(st);
    kam_fit(scr);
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
    kam_show_cursor(out, 1);
}

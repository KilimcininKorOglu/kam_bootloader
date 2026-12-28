/* KAM line editor. The text is wrapped over several rows; every character
 * takes one cell, also one that the console cannot show. */

#include "kam/edit.h"

#define KAM_EDIT_TOP 3u    /* rows above the text */
#define KAM_EDIT_BOTTOM 3u /* rows below it */
#define KAM_KEY_DEL_CHAR 0x7Fu /* Backspace of a serial terminal */
#define KAM_EDIT_SAME ~(kam_usize)0

typedef struct kam_edit {
    char *text;
    kam_usize cap;
    kam_usize len;
    kam_usize at; /* the cursor, always at the start of a character */
    kam_usize width;
    kam_usize height;
    kam_usize top;  /* first row of the text on the screen */
    kam_usize last; /* last row of the text that is drawn */
} kam_edit_t;

/* ---------------- characters ---------------- */

static kam_usize kam_edit_next(const kam_edit_t *e, kam_usize at) {
    const char *s = e->text + at;
    if (*s)
        kam_show_next(&s);
    return (kam_usize)(s - e->text);
}

static kam_usize kam_edit_prev(const kam_edit_t *e, kam_usize at) {
    kam_usize i = 0, n;
    while (i < at && (n = kam_edit_next(e, i)) < at)
        i = n;
    return i;
}

/* Number of characters before at. */
static kam_usize kam_edit_cell(const kam_edit_t *e, kam_usize at) {
    kam_usize i, n = 0;
    for (i = 0; i < at; i = kam_edit_next(e, i))
        n++;
    return n;
}

/* Where character number cell starts, or the end. */
static kam_usize kam_edit_offset(const kam_edit_t *e, kam_usize cell) {
    kam_usize i = 0;
    for (; cell > 0 && i < e->len; cell--)
        i = kam_edit_next(e, i);
    return i;
}

/* ---------------- keys ---------------- */

static kam_usize kam_edit_moved(const kam_edit_t *e, kam_u32 key) {
    kam_usize cell = kam_edit_cell(e, e->at);
    switch (key) {
    case KAM_KEY_LEFT:
        return kam_edit_prev(e, e->at);
    case KAM_KEY_RIGHT:
        return kam_edit_next(e, e->at);
    case KAM_KEY_UP:
        return cell >= e->width ? kam_edit_offset(e, cell - e->width) : e->at;
    case KAM_KEY_DOWN:
        return kam_edit_offset(e, cell + e->width);
    case KAM_KEY_HOME:
        return 0;
    case KAM_KEY_END:
        return e->len;
    default:
        return e->at;
    }
}

/* Remove the character at the cursor. */
static void kam_edit_delete(kam_edit_t *e) {
    kam_usize from = kam_edit_next(e, e->at), i = e->at;
    while (from <= e->len) /* with the terminator */
        e->text[i++] = e->text[from++];
    e->len = i - 1;
}

static void kam_edit_insert(kam_edit_t *e, char c) {
    kam_usize i;
    if (e->len + 1 >= e->cap)
        return;
    for (i = ++e->len; i > e->at; i--)
        e->text[i] = e->text[i - 1];
    e->text[e->at++] = c;
}

/* Returns where the text changed, or KAM_EDIT_SAME. */
static kam_usize kam_edit_input(kam_edit_t *e, kam_u32 key) {
    kam_usize len = e->len;
    if (key == KAM_KEY_BACKSPACE || key == KAM_KEY_DEL_CHAR) {
        if (e->at == 0)
            return KAM_EDIT_SAME;
        e->at = kam_edit_prev(e, e->at);
        kam_edit_delete(e);
        return e->at;
    }
    if (key == KAM_KEY_DELETE) {
        kam_edit_delete(e);
        return e->len != len ? e->at : KAM_EDIT_SAME;
    }
    if (key >= 32 && key < 127) {
        kam_edit_insert(e, (char)key);
        return e->len != len ? e->at - 1 : KAM_EDIT_SAME;
    }
    e->at = kam_edit_moved(e, key);
    return KAM_EDIT_SAME;
}

/* ---------------- screen ---------------- */

/* Draw the text from row on, and empty the rows that it no longer needs. */
static void kam_edit_draw(const kam_screen_t *scr, kam_edit_t *e,
                          kam_usize row) {
    kam_char16 line[KAM_LINE_MAX + 1];
    kam_usize last = kam_edit_cell(e, e->len) / e->width;
    const char *s;
    if (row < e->top)
        row = e->top;
    s = e->text + kam_edit_offset(e, row * e->width);
    for (; row < e->top + e->height && (row <= last || row <= e->last);
         row++) {
        kam_usize n = 0;
        while (n < e->width && *s)
            line[n++] = (kam_char16)kam_show_next(&s);
        line[n] = 0;
        scr->print(scr->ctx, (kam_u32)(KAM_EDIT_TOP + row - e->top), line, 0);
    }
    e->last = last;
}

static void kam_edit_show_cursor(const kam_screen_t *scr,
                                 const kam_edit_t *e) {
    kam_usize cell = kam_edit_cell(e, e->at);
    scr->cursor(scr->ctx,
                (kam_u32)(KAM_EDIT_TOP + cell / e->width - e->top),
                (kam_u32)(cell % e->width), 1);
}

/* Move the window to the cursor. 1 = it moved. */
static int kam_edit_scroll(kam_edit_t *e) {
    kam_usize row = kam_edit_cell(e, e->at) / e->width, old = e->top;
    if (row < e->top)
        e->top = row;
    if (row >= e->top + e->height)
        e->top = row - e->height + 1;
    return e->top != old;
}

static void kam_edit_open(const kam_screen_t *scr, const char *label,
                          kam_edit_t *e) {
    e->width = (scr->cols < KAM_LINE_MAX ? scr->cols : KAM_LINE_MAX) - 1;
    e->height = scr->rows - KAM_EDIT_TOP - KAM_EDIT_BOTTOM;
    e->top = 0;
    e->last = 0;
    kam_edit_scroll(e);
    scr->clear(scr->ctx);
    kam_print(scr, 0, "Command line for this start only:");
    kam_print(scr, 1, label);
    kam_edit_draw(scr, e, 0);
    kam_print(scr, scr->rows - 2, "Enter: start. Esc: back without a change.");
    kam_edit_show_cursor(scr, e);
}

static void kam_edit_update(const kam_screen_t *scr, kam_edit_t *e,
                            kam_usize changed) {
    if (kam_edit_scroll(e)) {
        e->last = e->top + e->height; /* every row shows something else */
        kam_edit_draw(scr, e, e->top);
    } else if (changed != KAM_EDIT_SAME) {
        kam_edit_draw(scr, e, kam_edit_cell(e, changed) / e->width);
    }
    kam_edit_show_cursor(scr, e);
}

int kam_edit_run(const kam_screen_t *scr, const char *label, char *text,
                 kam_usize cap) {
    kam_edit_t e;
    kam_u32 key;
    e.text = text;
    e.cap = cap;
    for (e.len = 0; text[e.len];)
        e.len++;
    e.at = e.len;
    kam_edit_open(scr, label, &e);
    for (;;) {
        key = scr->key(scr->ctx);
        if (key == KAM_KEY_ENTER || key == KAM_KEY_ESC)
            break;
        if (key)
            kam_edit_update(scr, &e, kam_edit_input(&e, key));
        else
            scr->tick(scr->ctx);
    }
    scr->cursor(scr->ctx, 0, 0, 0);
    return key == KAM_KEY_ENTER;
}

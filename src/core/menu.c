/* KAM boot menu: one list with a selection bar and one level of submenus. */

#include "kam/menu.h"

/* Direct keys, in item order. "e" is not one of them: it edits. */
static const char kam_hotkeys[] = "123456789abcdfghijklmnopqrstuvwxyz";

#define KAM_HOTKEYS (sizeof(kam_hotkeys) - 1)
#define KAM_MENU_TOP 2u    /* rows above the items */
#define KAM_MENU_BOTTOM 4u /* rows below them */

/* ---------------- text ---------------- */

typedef struct kam_line {
    kam_char16 *p;
    kam_usize n;
} kam_line_t;

static void kam_line_char(kam_line_t *l, kam_u32 c) {
    if (l->n < KAM_LINE_MAX)
        l->p[l->n++] = (kam_char16)c;
    l->p[l->n] = 0;
}

/* Number of bytes that follow the first byte of a UTF-8 character. */
static kam_u32 kam_utf8_more(kam_u8 c) {
    if (c < 0xC0)
        return 0;
    if (c < 0xE0)
        return 1;
    return c < 0xF0 ? 2 : 3;
}

/* No control character, no surrogate, and it fits into 16 bits. */
static int kam_can_show(kam_u32 c) {
    if (c < 0x20 || (c >= 0x7F && c < 0xA0))
        return 0;
    return c < 0xD800 || (c >= 0xE000 && c <= 0xFFFF);
}

kam_u32 kam_show_next(const char **s) {
    kam_u8 first = (kam_u8)*(*s)++;
    kam_u32 left = kam_utf8_more(first);
    kam_u32 c = left ? first & (0x3Fu >> left) : first;
    for (; left > 0 && ((kam_u8)**s & 0xC0) == 0x80; left--)
        c = (c << 6) | ((kam_u8)*(*s)++ & 0x3Fu);
    return left == 0 && kam_can_show(c) ? c : '?';
}

/* Append UTF-8. */
static void kam_line_text(kam_line_t *l, const char *s) {
    while (*s)
        kam_line_char(l, kam_show_next(&s));
}

static void kam_line_num(kam_line_t *l, kam_usize v) {
    kam_usize unit = 1;
    while (v / unit >= 10)
        unit *= 10;
    for (; unit > 0; unit /= 10)
        kam_line_char(l, (kam_u32)('0' + v / unit % 10));
}

static const char *kam_kind_name(kam_entry_kind_t kind) {
    switch (kind) {
    case KAM_ENTRY_ELF:
        return " [elf]";
    case KAM_ENTRY_EFI:
        return " [efi]";
    case KAM_ENTRY_ISO:
        return " [iso]";
    case KAM_ENTRY_LINUX:
        return " [linux]";
    default:
        return " ...";
    }
}

/* ---------------- state ---------------- */

static int kam_has_items(const kam_list_t *list, kam_u32 menu) {
    kam_usize i;
    for (i = 0; i < list->count; i++) {
        if (list->entries[i].menu == menu)
            return 1;
    }
    return 0;
}

/* A submenu without entries is not shown. */
static int kam_shown(const kam_list_t *list, kam_usize i, kam_u32 menu) {
    const kam_entry_t *e = &list->entries[i];
    return e->menu == menu &&
           (e->kind != KAM_ENTRY_MENU || kam_has_items(list, e->opens));
}

/* Move the window so that the selection is inside. */
static void kam_menu_scroll(kam_menu_t *m) {
    if (m->sel < m->top)
        m->top = m->sel;
    if (m->sel >= m->top + m->height)
        m->top = m->sel - m->height + 1;
}

static void kam_menu_open(kam_menu_t *m, kam_u32 menu, kam_usize sel) {
    kam_usize i;
    m->open = menu;
    m->count = 0;
    for (i = 0; i < m->list->count; i++) {
        if (kam_shown(m->list, i, menu))
            m->items[m->count++] = i;
    }
    m->sel = sel < m->count ? sel : 0;
    m->top = 0;
    kam_menu_scroll(m);
}

void kam_menu_init(kam_menu_t *m, const kam_list_t *list, kam_usize height) {
    m->list = list;
    m->height = height > 0 ? height : 1;
    m->back = 0;
    kam_menu_open(m, 0, 0);
}

static kam_usize kam_menu_choose(kam_menu_t *m, kam_usize item) {
    const kam_entry_t *e = &m->list->entries[m->items[item]];
    if (e->kind != KAM_ENTRY_MENU)
        return m->items[item];
    m->back = item;
    kam_menu_open(m, e->opens, 0);
    return KAM_MENU_STAY;
}

/* Item of a direct key, or KAM_MENU_STAY. */
static kam_usize kam_menu_hotkey(const kam_menu_t *m, kam_u32 key) {
    kam_usize i;
    if (key >= 'A' && key <= 'Z')
        key += 32;
    for (i = 0; i < KAM_HOTKEYS && i < m->count; i++) {
        if (key == (kam_u32)kam_hotkeys[i])
            return i;
    }
    return KAM_MENU_STAY;
}

/* Selection after a cursor key. Up and down go around the ends. */
static kam_usize kam_menu_moved(const kam_menu_t *m, kam_u32 key) {
    kam_usize last = m->count - 1;
    kam_usize page = m->height;
    switch (key) {
    case KAM_KEY_UP:
        return (m->sel + last) % m->count;
    case KAM_KEY_DOWN:
        return (m->sel + 1) % m->count;
    case KAM_KEY_PGUP:
        return m->sel > page ? m->sel - page : 0;
    case KAM_KEY_PGDN:
        return m->sel + page < last ? m->sel + page : last;
    case KAM_KEY_HOME:
        return 0;
    case KAM_KEY_END:
        return last;
    default:
        return m->sel;
    }
}

/* Esc: one menu up. */
static kam_usize kam_menu_leave(kam_menu_t *m) {
    if (m->open == 0)
        return m->list->inner ? KAM_MENU_BACK : KAM_MENU_STAY;
    kam_menu_open(m, 0, m->back);
    return KAM_MENU_STAY;
}

kam_usize kam_menu_input(kam_menu_t *m, kam_u32 key) {
    kam_usize item = kam_menu_hotkey(m, key);
    if (m->count == 0)
        return KAM_MENU_STAY;
    if (key == KAM_KEY_ENTER)
        item = m->sel;
    if (item != KAM_MENU_STAY)
        return kam_menu_choose(m, item);
    if (key == KAM_KEY_ESC || key == KAM_KEY_BACKSPACE)
        return kam_menu_leave(m);
    m->sel = kam_menu_moved(m, key);
    kam_menu_scroll(m);
    return KAM_MENU_STAY;
}

/* The nth entry that menu shows and that starts something, or
 * KAM_MENU_STAY. */
static kam_usize kam_nth(const kam_list_t *list, kam_u32 menu, kam_usize n) {
    kam_usize i;
    for (i = 0; i < list->count; i++) {
        if (kam_shown(list, i, menu) &&
            list->entries[i].kind != KAM_ENTRY_UNLOCK && n-- == 0)
            return i;
    }
    return KAM_MENU_STAY;
}

kam_usize kam_menu_default(const kam_list_t *list, kam_usize def) {
    kam_usize i = kam_nth(list, 0, def);
    if (i == KAM_MENU_STAY)
        i = kam_nth(list, 0, 0);
    if (i != KAM_MENU_STAY && list->entries[i].kind == KAM_ENTRY_MENU)
        i = kam_nth(list, list->entries[i].opens, 0);
    return i;
}

int kam_menu_empty(const kam_list_t *list) {
    kam_usize i;
    for (i = 0; i < list->count; i++) {
        if (list->entries[i].kind == KAM_ENTRY_UNLOCK)
            return 0;
    }
    return kam_menu_default(list, 0) == KAM_MENU_STAY;
}

/* The item of the open menu that starts entry i, or leads to it. */
static kam_usize kam_menu_item(const kam_menu_t *m, kam_usize entry) {
    kam_u32 menu = m->list->entries[entry].menu;
    kam_usize i;
    for (i = 0; i < m->count; i++) {
        const kam_entry_t *e = &m->list->entries[m->items[i]];
        if (m->items[i] == entry ||
            (menu != 0 && e->kind == KAM_ENTRY_MENU && e->opens == menu))
            return i;
    }
    return 0;
}

/* ---------------- screen ---------------- */

static const char *kam_mark_text(kam_mark_t mark) {
    if (mark == KAM_MARK_NONE)
        return "";
    return mark == KAM_MARK_LAST ? "[last] " : "[previous] ";
}

void kam_menu_text(const kam_menu_t *m, kam_usize i, kam_char16 *line) {
    const kam_entry_t *e = &m->list->entries[m->items[i]];
    kam_line_t l = {line, 0};
    line[0] = 0;
    kam_line_char(&l, i < KAM_HOTKEYS ? (kam_u32)kam_hotkeys[i] : ' ');
    kam_line_text(&l, i < KAM_HOTKEYS ? ") " : "  ");
    if (e->vol > 0) { /* our own volume needs no name */
        kam_line_text(&l, "[hd");
        kam_line_num(&l, e->vol);
        kam_line_text(&l, "] ");
    }
    kam_line_text(&l, kam_mark_text(e->mark));
    kam_line_text(&l, e->label);
    kam_line_text(&l, kam_kind_name(e->kind));
}

void kam_print(const kam_screen_t *scr, kam_u32 row, const char *s) {
    kam_char16 line[KAM_LINE_MAX + 1];
    kam_line_t l = {line, 0};
    line[0] = 0;
    kam_line_text(&l, s);
    scr->print(scr->ctx, row, line, 0);
}

static void kam_draw_items(const kam_screen_t *scr, const kam_menu_t *m) {
    kam_char16 line[KAM_LINE_MAX + 1];
    kam_usize i;
    for (i = 0; i < m->height; i++) {
        kam_usize item = m->top + i;
        line[0] = 0;
        if (item < m->count)
            kam_menu_text(m, item, line);
        scr->print(scr->ctx, (kam_u32)(KAM_MENU_TOP + i), line,
                   item < m->count && item == m->sel);
    }
}

/* "Booting 1 in 5s" while a countdown runs. */
static void kam_draw_status(const kam_screen_t *scr, kam_usize def,
                            kam_usize timeout) {
    kam_char16 line[KAM_LINE_MAX + 1];
    kam_line_t l = {line, 0};
    line[0] = 0;
    if (timeout == KAM_MENU_FOREVER) {
        kam_line_text(&l, "Select an entry.");
    } else {
        kam_line_text(&l, "Booting ");
        kam_line_num(&l, def + 1);
        kam_line_text(&l, " in ");
        kam_line_num(&l, timeout);
        kam_line_text(&l, "s");
    }
    scr->print(scr->ctx, scr->rows - 3, line, 0);
}

static void kam_draw_frame(const kam_screen_t *scr, const char *notice) {
    scr->clear(scr->ctx);
    kam_print(scr, 0, "KAM " KAM_VERSION);
    kam_print(scr, scr->rows - 2,
              "Up/Down and Enter, or the key of an entry. e: edit. Esc: back.");
    if (notice[0])
        kam_print(scr, 1, notice);
}

/* Draws what the last key changed. */
static void kam_redraw(const kam_screen_t *scr, const kam_menu_t *m,
                       kam_u32 old_open, kam_usize old_top,
                       kam_usize old_sel) {
    kam_char16 line[KAM_LINE_MAX + 1];
    if (m->open != old_open || m->top != old_top) {
        kam_draw_items(scr, m);
        return;
    }
    if (m->sel == old_sel)
        return;
    kam_menu_text(m, old_sel, line);
    scr->print(scr->ctx, (kam_u32)(KAM_MENU_TOP + old_sel - m->top), line, 0);
    kam_menu_text(m, m->sel, line);
    scr->print(scr->ctx, (kam_u32)(KAM_MENU_TOP + m->sel - m->top), line, 1);
}

/* "e" on an entry that takes a command line. */
static int kam_menu_edits(const kam_menu_t *m, kam_u32 key) {
    kam_entry_kind_t kind;
    if ((key != 'e' && key != 'E') || m->count == 0)
        return 0;
    kind = m->list->entries[m->items[m->sel]].kind;
    return kind == KAM_ENTRY_LINUX || kind == KAM_ENTRY_EFI;
}

/* One key. Returns the entry to start or to edit, or KAM_MENU_STAY. */
static kam_usize kam_menu_key(kam_menu_t *m, kam_u32 key, int *edit) {
    if (key == 0)
        return KAM_MENU_STAY;
    *edit = kam_menu_edits(m, key);
    return *edit ? m->items[m->sel] : kam_menu_input(m, key);
}

static kam_usize kam_menu_loop(const kam_screen_t *scr, kam_menu_t *m,
                               kam_usize timeout, kam_usize def, int *edit) {
    kam_usize item = m->sel;
    *edit = 0;
    while (timeout > 0) {
        kam_u32 open = m->open;
        kam_usize top = m->top, sel = m->sel;
        kam_usize entry = kam_menu_key(m, scr->key(scr->ctx), edit);
        if (entry != KAM_MENU_STAY)
            return entry;
        kam_redraw(scr, m, open, top, sel);
        /* A key that moved something: the user takes over. */
        if (timeout != KAM_MENU_FOREVER &&
            (m->open != open || m->sel != sel)) {
            timeout = KAM_MENU_FOREVER;
            kam_draw_status(scr, item, timeout);
        }
        if (scr->tick(scr->ctx) && timeout != KAM_MENU_FOREVER)
            kam_draw_status(scr, item, --timeout);
    }
    return def;
}

kam_usize kam_menu_run(const kam_screen_t *scr, const kam_list_t *list,
                       kam_usize timeout, kam_usize def, const char *notice,
                       int *edit) {
    static kam_menu_t m;
    if (def == KAM_MENU_STAY) { /* only encrypted disks so far */
        def = 0;
        timeout = KAM_MENU_FOREVER;
    }
    kam_menu_init(&m, list, scr->rows - KAM_MENU_TOP - KAM_MENU_BOTTOM);
    m.sel = kam_menu_item(&m, def);
    kam_menu_scroll(&m);
    kam_draw_frame(scr, notice);
    kam_draw_items(scr, &m);
    kam_draw_status(scr, m.sel, timeout);
    return kam_menu_loop(scr, &m, timeout, def, edit);
}

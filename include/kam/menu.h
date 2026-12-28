#ifndef KAM_MENU_H
#define KAM_MENU_H

/* The boot menu, shared by the UEFI and the BIOS path. The caller brings
 * the screen and the keyboard. */

#include "types.h"
#include "entries.h"

/* Keys: ASCII, or one of these. 0 = no key waits. */
#define KAM_KEY_BACKSPACE 0x08u
#define KAM_KEY_ENTER 0x0Du
#define KAM_KEY_ESC 0x1Bu
#define KAM_KEY_UP 0x101u
#define KAM_KEY_DOWN 0x102u
#define KAM_KEY_PGUP 0x103u
#define KAM_KEY_PGDN 0x104u
#define KAM_KEY_HOME 0x105u
#define KAM_KEY_END 0x106u
#define KAM_KEY_LEFT 0x107u
#define KAM_KEY_RIGHT 0x108u
#define KAM_KEY_DELETE 0x109u

#define KAM_MENU_FOREVER ~(kam_usize)0 /* no countdown */
#define KAM_MENU_STAY ~(kam_usize)0    /* nothing chosen yet */
#define KAM_MENU_BACK (KAM_MENU_STAY - 1) /* to the menu around this one */
#define KAM_LINE_MAX 200u              /* wider screens stay empty there */

typedef struct kam_screen {
    void *ctx;
    kam_u32 cols;
    kam_u32 rows;
    void (*clear)(void *ctx);
    /* Print a whole row. line has at most KAM_LINE_MAX characters. */
    void (*print)(void *ctx, kam_u32 row, const kam_char16 *line,
                  int selected);
    kam_u32 (*key)(void *ctx);
    /* Wait a moment. 1 = another second is over. */
    int (*tick)(void *ctx);
    /* Show the cursor there, or hide it. */
    void (*cursor)(void *ctx, kam_u32 row, kam_u32 col, int on);
} kam_screen_t;

/* Take one UTF-8 character from *s, which is not at its end. What the
 * console cannot show becomes '?': text must not move the cursor. */
kam_u32 kam_show_next(const char **s);

/* Print the text as a whole row. */
void kam_print(const kam_screen_t *scr, kam_u32 row, const char *s);

typedef struct kam_menu {
    const kam_list_t *list;
    kam_usize items[KAM_LIST_MAX]; /* entries of the open menu */
    kam_usize count;
    kam_usize sel; /* index in items */
    kam_usize top; /* first item on the screen */
    kam_usize height;
    kam_usize back; /* item of the main menu that opened this one */
    kam_u32 open;   /* number of the open menu, 0 = main */
} kam_menu_t;

/* Upper-case ASCII, everything else as it is. */
static inline kam_char16 kam_fold(kam_char16 c) {
    return (kam_char16)(c >= 'a' && c <= 'z' ? c - 32 : c);
}

static inline int kam_path_eq(const kam_char16 *a, const kam_char16 *b) {
    kam_usize i;
    for (i = 0; kam_fold(a[i]) == kam_fold(b[i]); i++) {
        if (kam_fold(a[i]) == 0)
            return 1;
    }
    return 0;
}

/* Open the main menu with room for height items. */
void kam_menu_init(kam_menu_t *m, const kam_list_t *list, kam_usize height);

/* Handle one key. Returns the entry to start, KAM_MENU_STAY or, from the
 * main menu of an inner list, KAM_MENU_BACK. */
kam_usize kam_menu_input(kam_menu_t *m, kam_u32 key);

/* The entry that starts without a key: item def of the main menu, or the
 * first one. A submenu stands for its first entry. An encrypted disk does
 * not count. KAM_MENU_STAY = there is nothing to start. */
kam_usize kam_menu_default(const kam_list_t *list, kam_usize def);

/* 1 = the list can start nothing and open no disk. */
int kam_menu_empty(const kam_list_t *list);

/* The text of item i, "1) label [elf]". line has KAM_LINE_MAX + 1 units. */
void kam_menu_text(const kam_menu_t *m, kam_usize i, kam_char16 *line);

/* Show the menu until the user or the countdown decides. def is the entry
 * for the countdown, also one of a submenu. Without one (KAM_MENU_STAY)
 * the menu waits, the list must not be empty then. notice: one more line, may be
 * "".
 * *edit = 1: the user wants to change the command line first. */
kam_usize kam_menu_run(const kam_screen_t *scr, const kam_list_t *list,
                       kam_usize timeout, kam_usize def, const char *notice,
                       int *edit);

#endif

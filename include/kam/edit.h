#ifndef KAM_EDIT_H
#define KAM_EDIT_H

/* Edit one long line on the menu screen, for example a command line. */

#include "menu.h"

/* text: UTF-8 with a terminator, changed in place, cap bytes long with the
 * terminator. label: what the line belongs to. 1 = Enter, 0 = Esc. */
int kam_edit_run(const kam_screen_t *scr, const char *label, char *text,
                 kam_usize cap);

#endif

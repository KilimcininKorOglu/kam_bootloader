#ifndef KAM_CONSOLE_H
#define KAM_CONSOLE_H

#include "efi.h"

#define KAM_CONSOLE_BUF 128u

/* Print ASCII to the UEFI console. Converts narrow string -> CHAR16 and
 * every '\n' -> "\r\n". Long strings go out in several chunks. */
static inline void kam_puts(kam_system_table_t *st, const char *s) {
    kam_char16 buf[KAM_CONSOLE_BUF];
    kam_usize i = 0;
    if (!st || !st->con_out || !st->con_out->output_string)
        return;
    for (; *s; s++) {
        if (*s == '\n')
            buf[i++] = (kam_char16)'\r';
        buf[i++] = (kam_char16)(kam_u8)*s;
        /* Keep room for one more "\r\n" plus the terminator. */
        if (i + 3 > KAM_CONSOLE_BUF) {
            buf[i] = 0;
            st->con_out->output_string(st->con_out, buf);
            i = 0;
        }
    }
    if (i) {
        buf[i] = 0;
        st->con_out->output_string(st->con_out, buf);
    }
}

#endif

#ifndef KAM_BIOS_CONSOLE_H
#define KAM_BIOS_CONSOLE_H

/* Dual console for the 64-bit BIOS payload: VGA text buffer + COM1 serial.
 * No libc. */

#include "types.h"
#include "bios_addrs.h"
#include "cpu.h"

#define KAM_VGA_BASE ((volatile kam_u16 *)0xB8000u)
#define KAM_VGA_COLS 80u
#define KAM_VGA_ROWS 25u

#define KAM_VGA_NORMAL 0x07u /* light gray on black */

static kam_u8 kam_vga_row;
static kam_u8 kam_vga_col;
static kam_u8 kam_vga_attr = KAM_VGA_NORMAL;

static inline void kam_serial_init(void) {
    kam_cpu_outb(0x3FB, 0x80);
    kam_cpu_outb(0x3F8, 0x01); /* divisor 1 = 115200 */
    kam_cpu_outb(0x3F9, 0x00);
    kam_cpu_outb(0x3FB, 0x03); /* 8N1 */
}

static inline void kam_serial_putc(char c) {
    while ((kam_cpu_inb(0x3FD) & 0x20) == 0) {
    }
    kam_cpu_outb(0x3F8, (kam_u8)c);
}

static inline void kam_vga_clear(void) {
    kam_u32 i;
    for (i = 0; i < KAM_VGA_COLS * KAM_VGA_ROWS; i++)
        KAM_VGA_BASE[i] = (kam_u16)(kam_vga_attr << 8 | ' ');
    kam_vga_row = 0;
    kam_vga_col = 0;
}

/* Next line. At the bottom every line moves up by one. */
static inline void kam_vga_newline(void) {
    kam_u32 i;
    kam_vga_col = 0;
    if (kam_vga_row + 1 < KAM_VGA_ROWS) {
        kam_vga_row++;
        return;
    }
    for (i = 0; i < KAM_VGA_COLS * (KAM_VGA_ROWS - 1); i++)
        KAM_VGA_BASE[i] = KAM_VGA_BASE[i + KAM_VGA_COLS];
    for (; i < KAM_VGA_COLS * KAM_VGA_ROWS; i++)
        KAM_VGA_BASE[i] = (kam_u16)(kam_vga_attr << 8 | ' ');
}

static inline void kam_vga_putc(char c) {
    if (c == '\n') {
        kam_vga_newline();
        return;
    }
    KAM_VGA_BASE[(kam_u32)kam_vga_row * KAM_VGA_COLS + kam_vga_col] =
        (kam_u16)(kam_vga_attr << 8 | (kam_u8)c);
    if (++kam_vga_col >= KAM_VGA_COLS)
        kam_vga_newline();
}

static inline void kam_cons_init(void) {
    kam_serial_init();
    kam_vga_clear();
}

static inline void kam_putc(char c) {
    if (c == '\n')
        kam_serial_putc('\r');
    kam_serial_putc(c);
    kam_vga_putc(c);
}

/* The cursor of the text page. */
static inline void kam_vga_cursor(kam_u32 cell) {
    kam_cpu_outb(0x3D4, 0x0E);
    kam_cpu_outb(0x3D5, (kam_u8)(cell >> 8));
    kam_cpu_outb(0x3D4, 0x0F);
    kam_cpu_outb(0x3D5, (kam_u8)cell);
}

/* The cursor follows: a question must show where the answer goes. */
static inline void kam_puts(const char *s) {
    while (*s)
        kam_putc(*s++);
    kam_vga_cursor((kam_u32)kam_vga_row * KAM_VGA_COLS + kam_vga_col);
}

static inline void kam_put_u64(kam_u64 v) {
    char buf[20];
    int i = 0;
    if (v == 0) {
        kam_putc('0');
        return;
    }
    while (v > 0 && i < 20) {
        buf[i++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (i > 0)
        kam_putc(buf[--i]);
}

static inline void kam_serial_puts(const char *s) {
    while (*s)
        kam_serial_putc(*s++);
}

/* Empty both screens. */
static inline void kam_cons_clear(void) {
    kam_serial_puts("\x1b[0m\x1b[2J\x1b[H");
    kam_vga_clear();
}

/* Move the cursor of both screens. Row KAM_VGA_ROWS hides that of the VGA
 * text page. */
static inline void kam_cons_cursor(kam_u32 row, kam_u32 col) {
    kam_vga_cursor(row * KAM_VGA_COLS + col);
    kam_serial_puts("\x1b[");
    kam_serial_putc((char)('0' + (row + 1) / 10));
    kam_serial_putc((char)('0' + (row + 1) % 10));
    kam_serial_putc(';');
    kam_serial_putc((char)('0' + (col + 1) / 10));
    kam_serial_putc((char)('0' + (col + 1) % 10));
    kam_serial_putc('H');
}

/* Replace a whole row. color is that of the text page, the serial line shows
 * a selected row in reverse. The text page has no Unicode: other characters
 * become '?'. */
static inline void kam_cons_row(kam_u32 row, const kam_u16 *line,
                                int selected, kam_u8 color) {
    volatile kam_u16 *cell = KAM_VGA_BASE + row * KAM_VGA_COLS;
    kam_u16 attr = (kam_u16)(color << 8);
    kam_u32 i;
    kam_serial_puts("\x1b[");
    kam_serial_putc((char)('0' + (row + 1) / 10));
    kam_serial_putc((char)('0' + (row + 1) % 10));
    kam_serial_puts(selected ? ";1H\x1b[7m" : ";1H\x1b[0m");
    for (i = 0; i < KAM_VGA_COLS && line[i]; i++) {
        char c = (char)(line[i] < 127 ? line[i] : '?');
        kam_serial_putc(c);
        cell[i] = (kam_u16)(attr | (kam_u8)c);
    }
    for (; i < KAM_VGA_COLS; i++)
        cell[i] = (kam_u16)(attr | ' ');
    kam_serial_puts("\x1b[0m\x1b[K");
}

#endif

/* The 64-bit part of the BIOS Linux fixture. It checks the state that
 * Documentation/arch/x86/boot.rst and zero-page.rst ask a loader for. Runs
 * at any address: no variables, no tables of pointers. */

#include "kam/raw_serial.h"

#define KAM_TEST_CMDLINE "kam-test console=ttyS0"
#define KAM_TEST_LAST " kam-last" /* ends a longer command line */
/* One file, or two with the second on a multiple of 4 bytes. */
#define KAM_TEST_INITRD "KAM-INITRD-DATA\0KAM-SECOND"
#define KAM_TEST_ONE 15u
#define KAM_TEST_TWO (sizeof(KAM_TEST_INITRD) - 1)
#define KAM_MIN_FREE (64u << 20)

static kam_u64 kam_get(const kam_u8 *p, int bytes) {
    kam_u64 v = 0;
    while (bytes > 0)
        v = v << 8 | p[--bytes];
    return v;
}

static int kam_same(const kam_u8 *p, const char *want, kam_usize n) {
    kam_usize i;
    for (i = 0; i < n; i++) {
        if (p[i] != (kam_u8)want[i])
            return 0;
    }
    return 1;
}

/* The wanted text alone, or with more text that ends in KAM_TEST_LAST. */
static int kam_cmdline_ok(const kam_u8 *s) {
    kam_usize n = 0;
    while (s[n])
        n++;
    if (!kam_same(s, KAM_TEST_CMDLINE, sizeof(KAM_TEST_CMDLINE) - 1))
        return 0;
    kam_raw_puts("KAM-LINUX command line characters: ");
    kam_raw_put_u64(n);
    kam_raw_puts("\n");
    return n == sizeof(KAM_TEST_CMDLINE) - 1 ||
           kam_same(s + n - (sizeof(KAM_TEST_LAST) - 1), KAM_TEST_LAST,
                    sizeof(KAM_TEST_LAST));
}

static int kam_initrd_ok(const kam_u8 *zp) {
    kam_u64 at = kam_get(zp + 0x218, 4) | kam_get(zp + 0x0C0, 4) << 32;
    kam_u64 size = kam_get(zp + 0x21C, 4) | kam_get(zp + 0x0C4, 4) << 32;
    if (size == KAM_TEST_TWO)
        kam_raw_puts("KAM-LINUX two initrd files\n");
    return (size == KAM_TEST_ONE || size == KAM_TEST_TWO) &&
           kam_same((const kam_u8 *)at, KAM_TEST_INITRD, size);
}

static int kam_map_ok(const kam_u8 *zp) {
    kam_u64 sum = 0;
    kam_u32 i;
    for (i = 0; i < zp[0x1E8]; i++) {
        if (kam_get(zp + 0x2D0 + i * 20 + 16, 4) == 1)
            sum += kam_get(zp + 0x2D0 + i * 20 + 8, 8);
    }
    return sum >= KAM_MIN_FREE;
}

/* Columns, lines and "is VGA" of struct screen_info. */
static int kam_screen_ok(const kam_u8 *zp) {
    return zp[0x07] == 80 && zp[0x0E] == 25 && zp[0x0F] == 1;
}

/* A loader that copies more than the header leaves the sentinel set, and
 * the kernel then throws away the extended fields. */
static int kam_header_ok(const kam_u8 *zp, kam_u64 start) {
    return zp[0x1EF] == 0 && kam_same(zp + 0x202, "HdrS", 4) &&
           zp[0x210] == 0xFF && kam_get(zp + 0x214, 4) == (kam_u32)start;
}

static int kam_check(const char *what, int ok) {
    if (!ok) {
        kam_raw_puts("KAM-LINUX bad ");
        kam_raw_puts(what);
        kam_raw_puts("\n");
    }
    return ok;
}

__attribute__((section(".text.entry"))) void
kam_bz_main(const kam_u8 *zp, kam_u64 start, kam_u32 cs, kam_u32 ds,
            kam_u64 flags) {
    const kam_u8 *cmdline = (const kam_u8 *)kam_get(zp + 0x228, 4);
    int ok;
    kam_raw_serial_init();
    ok = kam_check("segments", cs == 0x10 && ds == 0x18);
    ok &= kam_check("interrupt flag", (flags & 0x200) == 0);
    ok &= kam_check("header", kam_header_ok(zp, start));
    ok &= kam_check("command line", kam_cmdline_ok(cmdline));
    ok &= kam_check("initrd", kam_initrd_ok(zp));
    ok &= kam_check("memory map", kam_map_ok(zp));
    ok &= kam_check("screen", kam_screen_ok(zp));
    kam_raw_puts("KAM-LINUX at MB ");
    kam_raw_put_u64(start >> 20);
    kam_raw_puts(ok ? "\nKAM-LINUX-OK\n" : "\nKAM-LINUX failed\n");
    kam_raw_halt();
}

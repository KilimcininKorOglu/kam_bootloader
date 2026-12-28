/* Host tests of the colors (src/core/theme.c) and of the logo reader
 * (bmp.c). The expected values come from theme.h, from the palette of the PC
 * text screen and from the BMP headers in the Windows documentation. Built
 * with AddressSanitizer: the last test feeds damaged pictures. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kam/bmp.h"
#include "kam/config.h"
#include "kam/theme.h"

static int fails;

#define CHECK(c)                                                           \
    do {                                                                   \
        if (!(c)) {                                                        \
            printf("FAIL %d: %s\n", __LINE__, #c);                         \
            fails++;                                                       \
        }                                                                  \
    } while (0)

static kam_config_t cfg;

static const kam_theme_t *theme(const char *ini) {
    kam_config_parse((const kam_u8 *)ini, strlen(ini), &cfg);
    kam_theme_finish(&cfg.theme);
    return &cfg.theme;
}

static int colors(const char *ini, kam_u32 back, kam_u32 text,
                  kam_u32 sel_back, kam_u32 sel_text) {
    const kam_u32 *c = theme(ini)->color;
    return c[KAM_COLOR_BACK] == back && c[KAM_COLOR_TEXT] == text &&
           c[KAM_COLOR_SEL_BACK] == sel_back &&
           c[KAM_COLOR_SEL_TEXT] == sel_text;
}

static void test_colors(void) {
    CHECK(colors("background #102040\ntext #FFeedd\n"
                 "selected_background #ff8000\nselected_text #000001\n",
                 0x102040, 0xFFEEDD, 0xFF8000, 0x000001));
    CHECK(cfg.theme.used && cfg.list.skipped == 0);
    /* What is missing can be read on the background. */
    CHECK(colors("background #102040\n", 0x102040, 0xFFFFFF, 0xFFFFFF,
                 0x102040));
    CHECK(colors("background #ffff00\n", 0xFFFF00, 0x000000, 0x000000,
                 0xFFFF00));
    CHECK(colors("selected_background #ffff00\n", 0x000000, 0xAAAAAA,
                 0xFFFF00, 0x000000));
    /* The colors of the menu without a theme. */
    CHECK(colors("logo \\L.BMP\n", 0x000000, 0xAAAAAA, 0xAAAAAA, 0x000000));
    CHECK(cfg.theme.used && cfg.theme.logo[1] == 'L');
}

static int bad(const char *ini) {
    return !theme(ini)->used && cfg.list.skipped == 1;
}

static void test_bad_colors(void) {
    CHECK(bad("background blue\n"));
    CHECK(bad("background 102040\n"));
    CHECK(bad("background #10204\n"));
    CHECK(bad("background #1020401\n"));
    CHECK(bad("background #10204g\n"));
    CHECK(bad("background\n"));
    CHECK(bad("logo\n"));
    CHECK(!theme("backgrounds #102040\n")->used); /* unknown key */
    CHECK(!theme("[linux]\nbackground #102040\npath /k\n")->used);
}

static void test_text_screen(void) {
    const kam_theme_t *t = theme("timeout 3\n");
    CHECK(kam_theme_attr(t, 0) == 0x07 && kam_theme_attr(t, 1) == 0x70);
    t = theme("background #000090\ntext #ffff40\n"
              "selected_background #b00000\nselected_text #ffffff\n");
    CHECK(kam_theme_attr(t, 0) == 0x1E); /* yellow on blue */
    CHECK(kam_theme_attr(t, 1) == 0x4F); /* white on red */
    /* A background cannot be bright: white becomes light gray. */
    t = theme("background #ffffff\ntext #000000\n");
    CHECK(kam_theme_attr(t, 0) == 0x70);
    /* Two dark blues are one color there. The text must stay readable. */
    t = theme("background #0000a0\ntext #0000b0\n");
    CHECK(kam_theme_attr(t, 0) == 0x1F);
    t = theme("background #aaaaaa\ntext #a9a9a9\n");
    CHECK(kam_theme_attr(t, 0) == 0x70);
}

/* ---------------- pictures ---------------- */

static kam_u8 *file; /* exactly as long as the file, for AddressSanitizer */
static kam_usize file_n;

static void put(kam_usize at, kam_u32 v, int n) {
    while (n-- > 0) {
        file[at++] = (kam_u8)v;
        v >>= 8;
    }
}

/* 2 x 3 pixels. Pixel (x, y) from the top has the color y * 16 + x + 1. */
static void make(kam_u32 bits, kam_u32 packing, int down) {
    kam_u32 depth = bits / 8, stride = (2 * depth + 3) / 4 * 4;
    kam_u32 at = packing == 3 ? 66 : 54, x, y;
    free(file);
    file_n = at + stride * 3;
    file = calloc(file_n, 1);
    if (!file) {
        printf("FAIL: out of memory\n");
        exit(1);
    }
    file[0] = 'B';
    file[1] = 'M';
    put(10, at, 4);
    put(14, 40, 4);
    put(18, 2, 4);
    put(22, down ? (kam_u32)-3 : 3, 4);
    put(26, 1, 2);
    put(28, bits, 2);
    put(30, packing, 4);
    if (packing == 3) {
        put(54, 0xFF0000, 4);
        put(58, 0x00FF00, 4);
        put(62, 0x0000FF, 4);
    }
    for (y = 0; y < 3; y++) {
        for (x = 0; x < 2; x++)
            put(at + (down ? y : 2 - y) * stride + x * depth,
                0x120000 + y * 16 + x + 1, 3);
    }
}

static int picture_ok(void) {
    kam_bmp_t b;
    return kam_bmp_open(&b, file, file_n) && b.w == 2 && b.h == 3 &&
           kam_bmp_at(&b, 0, 0) == 0x120001 &&
           kam_bmp_at(&b, 1, 0) == 0x120002 &&
           kam_bmp_at(&b, 0, 2) == 0x120021 &&
           kam_bmp_at(&b, 1, 2) == 0x120022;
}

static int refused(kam_usize at, kam_u32 v, int n) {
    kam_bmp_t b;
    make(24, 0, 0);
    put(at, v, n);
    return !kam_bmp_open(&b, file, file_n);
}

static void test_picture(void) {
    kam_bmp_t b;
    make(24, 0, 0);
    CHECK(picture_ok());
    make(24, 0, 1);
    CHECK(picture_ok());
    make(32, 0, 0);
    CHECK(picture_ok());
    make(32, 3, 1);
    CHECK(picture_ok());
    put(54, 0xFF, 4); /* red and blue in the other order */
    CHECK(!picture_ok());
    make(24, 0, 0);
    CHECK(!kam_bmp_open(&b, file, file_n - 1));
    CHECK(!kam_bmp_open(&b, file, 53));
    CHECK(!kam_bmp_open(&b, file, 0));
    CHECK(refused(0, 'X', 1));
    CHECK(refused(10, 0xFFFFFFFF, 4)); /* start of the pixels */
    CHECK(refused(10, 10, 4));
    CHECK(refused(14, 12, 4)); /* the header of OS/2 */
    CHECK(refused(18, 0, 4));
    CHECK(refused(18, 0x40000001, 4)); /* overflows 32 bits */
    CHECK(refused(22, 0, 4));
    CHECK(refused(22, 0x80000000, 4));
    CHECK(refused(22, 4, 4));
    CHECK(refused(28, 8, 2)); /* a palette */
    CHECK(refused(30, 1, 4)); /* run length */
}

static void test_damaged(void) {
    kam_u32 sum = 0, x, y;
    int i, opened = 0;
    srand(7);
    for (i = 0; i < 200000; i++) {
        kam_bmp_t b;
        int k;
        make(i & 1 ? 32 : 24, i & 2 && i & 1 ? 3 : 0, i & 4);
        for (k = rand() % 4; k >= 0; k--)
            file[rand() % 54] = (kam_u8)rand();
        if (!kam_bmp_open(&b, file, file_n))
            continue;
        opened++;
        for (y = 0; y < b.h; y++) {
            for (x = 0; x < b.w; x++)
                sum += kam_bmp_at(&b, x, y);
        }
    }
    CHECK(opened > 1000 && sum != 0);
}

int main(void) {
    test_colors();
    test_bad_colors();
    test_text_screen();
    test_picture();
    test_damaged();
    free(file);
    if (fails) {
        printf("unit_theme: %d failed\n", fails);
        return 1;
    }
    printf("unit_theme: OK\n");
    return 0;
}

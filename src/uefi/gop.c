/* KAM GOP header. Picks the first >=640x480 direct-color mode, sets it,
 * and paints art straight into the linear framebuffer. */

#include "kam/gop.h"
#include "kam/efi.h"

#define KAM_BG_R 0x0Au
#define KAM_BG_G 0x14u
#define KAM_BG_B 0x1Eu
#define KAM_BAR_R 0xB4u
#define KAM_BAR_G 0x5Au
#define KAM_BAR_B 0x00u
#define KAM_BAR_H 96u
#define KAM_MIN_W 640u
#define KAM_MIN_H 480u

typedef struct kam_canvas {
    kam_u32 *fb;
    const kam_gop_info_t *info;
} kam_canvas_t;

static kam_u32 kam_pack(kam_u8 r, kam_u8 g, kam_u8 b, kam_u32 fmt) {
    if (fmt == 1) /* BGRR: byte0 = blue */
        return (kam_u32)b | ((kam_u32)g << 8) | ((kam_u32)r << 16);
    /* RGBR: byte0 = red */
    return (kam_u32)r | ((kam_u32)g << 8) | ((kam_u32)b << 16);
}

static void kam_fill(const kam_canvas_t *c, kam_u32 x0, kam_u32 y0,
                     kam_u32 x1, kam_u32 y1, kam_u32 color) {
    kam_u32 y, x;
    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++)
            c->fb[(kam_usize)y * c->info->ppsl + x] = color;
    }
}

/* Direct color and large enough for the art. */
static int kam_mode_ok(const kam_gop_info_t *info) {
    return info && (info->fmt == 0 || info->fmt == 1) &&
           info->w >= KAM_MIN_W && info->h >= KAM_MIN_H;
}

/* Set the first mode that fits. */
static int kam_set_mode(kam_gop_t *gop) {
    kam_u32 m;
    for (m = 0; m < gop->mode->maxmode; m++) {
        kam_gop_info_t *info = 0;
        kam_usize size = 0;
        if (!KAM_EFI_ERROR(gop->query(gop, m, &size, &info)) &&
            kam_mode_ok(info))
            return !KAM_EFI_ERROR(gop->set_mode(gop, m));
    }
    return 0;
}

static void kam_paint(const kam_canvas_t *c) {
    kam_u32 w = c->info->w, h = c->info->h, fmt = c->info->fmt;
    kam_u32 white = kam_pack(0xFF, 0xFF, 0xFF, fmt);
    kam_u32 i;

    kam_fill(c, 0, 0, w, h, kam_pack(KAM_BG_R, KAM_BG_G, KAM_BG_B, fmt));
    kam_fill(c, 0, 0, w, KAM_BAR_H,
             kam_pack(KAM_BAR_R, KAM_BAR_G, KAM_BAR_B, fmt));
    /* White frame, 2px. */
    kam_fill(c, 0, 0, w, 2, white);
    kam_fill(c, 0, h - 2, w, h, white);
    kam_fill(c, 0, 0, 2, h, white);
    kam_fill(c, w - 2, 0, w, h, white);
    /* Three ascending signal bars inside the header. */
    for (i = 0; i < 3; i++) {
        kam_u32 x0 = 20 + i * 20;
        kam_u32 top = KAM_BAR_H - 8 - (24 + i * 16);
        kam_fill(c, x0, top, x0 + 10, KAM_BAR_H - 8, white);
    }
}

int kam_gop_draw(struct kam_boot_services *bs, kam_u32 *w_out,
                 kam_u32 *h_out) {
    kam_gop_t *gop = 0;
    kam_canvas_t c;

    if (KAM_EFI_ERROR(bs->locateproto(&KAM_GUID_GOP, 0, (void **)&gop)) ||
        !gop || !gop->mode || !kam_set_mode(gop))
        return 0;
    /* Read the mode again: SetMode changes stride and base. */
    c.info = gop->mode->info;
    c.fb = (kam_u32 *)gop->mode->fb_base;
    if (!kam_mode_ok(c.info) || !c.fb)
        return 0;
    kam_paint(&c);
    *w_out = c.info->w;
    *h_out = c.info->h;
    return 1;
}

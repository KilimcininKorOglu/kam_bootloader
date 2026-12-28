#ifndef KAM_GOP_H
#define KAM_GOP_H

/* GOP header art: dark background, orange top bar, white frame and three
 * signal bars. Setup and painting are apart, because the text console
 * shares the framebuffer: every line of text must come before the art, or
 * it writes over the picture and scrolls it. */

#include "efi.h"

typedef struct kam_canvas {
    kam_u32 *fb;
    const kam_gop_info_t *info;
} kam_canvas_t;

/* Set a usable graphics mode and fill in the canvas. 0 = there is none. */
int kam_gop_setup(kam_boot_services_t *bs, kam_canvas_t *c);

void kam_gop_paint(const kam_canvas_t *c);

#endif

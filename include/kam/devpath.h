#ifndef KAM_DEVPATH_H
#define KAM_DEVPATH_H

/* UEFI device paths: a list of nodes, each with its length at +2, closed
 * by an end node (type 0x7F, subtype 0xFF). */

#include "types.h"

/* Bytes before the end node, or 0 when the path is broken. */
static inline kam_usize kam_devpath_len(const kam_u8 *p) {
    kam_usize off = 0;
    while (p[off] != 0x7F || p[off + 1] != 0xFF) {
        kam_usize len = (kam_usize)p[off + 2] | ((kam_usize)p[off + 3] << 8);
        if (len < 4)
            return 0;
        off += len;
    }
    return off;
}

/* path is the device parent or something behind it. */
static inline int kam_devpath_under(const kam_u8 *path, const kam_u8 *parent) {
    kam_usize len = kam_devpath_len(parent);
    kam_usize i;
    if (len == 0 || kam_devpath_len(path) < len)
        return 0;
    for (i = 0; i < len; i++) {
        if (path[i] != parent[i])
            return 0;
    }
    return 1;
}

#endif

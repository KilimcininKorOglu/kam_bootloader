#ifndef KAM_DEVPATH_H
#define KAM_DEVPATH_H

/* UEFI device paths: a list of nodes, each with its length at +2, closed
 * by an end node (type 0x7F, subtype 0xFF). */

#include "types.h"
#include "menu.h"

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

/* The first file path node (type 4, subtype 4) of path names this file.
 * file is upper or lower case ASCII, NUL-terminated. */
static inline int kam_devpath_names(const kam_u8 *path, const kam_u16 *file) {
    kam_usize len = kam_devpath_len(path);
    kam_usize off = 0, end, i;
    while (off < len && (path[off] != 4 || path[off + 1] != 4))
        off += (kam_usize)path[off + 2] | ((kam_usize)path[off + 3] << 8);
    if (off >= len)
        return 0;
    end = off + ((kam_usize)path[off + 2] | ((kam_usize)path[off + 3] << 8));
    for (i = off + 4; i + 1 < end; i += 2, file++) {
        kam_u16 c = (kam_u16)(path[i] | (path[i + 1] << 8));
        if (kam_fold(c) != kam_fold(*file))
            return 0;
        if (c == 0)
            return 1;
    }
    return *file == 0;
}

/* The first file path node of path names a file in the directory of file,
 * which has '\' before every name. */
static inline int kam_devpath_beside(const kam_u8 *path, const kam_u16 *file) {
    kam_usize len = kam_devpath_len(path), off = 0, end, dir = 0, i;
    while (off < len && (path[off] != 4 || path[off + 1] != 4))
        off += (kam_usize)path[off + 2] | ((kam_usize)path[off + 3] << 8);
    if (off >= len)
        return 0;
    end = off + ((kam_usize)path[off + 2] | ((kam_usize)path[off + 3] << 8));
    for (i = 0; file[i]; i++) {
        if (file[i] == '\\')
            dir = i + 1;
    }
    for (i = 0, off += 4; off + 1 < end; i++, off += 2) {
        kam_u16 c = (kam_u16)(path[off] | (path[off + 1] << 8));
        if (i < dir ? kam_fold(c) != kam_fold(file[i]) : c == '\\')
            return 0;
    }
    return i > dir;
}

/* Bytes of the nodes that name the whole disk: up to the partition node
 * (type 4, subtype 1 on a disk or 2 on a CD). */
static inline kam_usize kam_devpath_disk(const kam_u8 *p) {
    kam_usize len = kam_devpath_len(p), off = 0;
    while (off < len && (p[off] != 4 || (p[off + 1] != 1 && p[off + 1] != 2)))
        off += (kam_usize)p[off + 2] | ((kam_usize)p[off + 3] << 8);
    return off;
}

/* What tells a volume apart and stays when the disk moves to another port:
 * the node of its partition, with the signature of the disk, and what is
 * behind it. Without a signature it is the whole path. */
static inline const kam_u8 *kam_devpath_volume(const kam_u8 *p,
                                               kam_usize *n) {
    kam_usize len = kam_devpath_len(p), off = kam_devpath_disk(p);
    *n = len;
    if (off >= len || p[off + 1] != 1 || p[off + 2] != 42 || p[off + 3] != 0 ||
        p[off + 41] == 0)
        return p;
    *n = len - off;
    return p + off;
}

/* a and b lie on the same disk. */
static inline int kam_devpath_same_disk(const kam_u8 *a, const kam_u8 *b) {
    kam_usize n = kam_devpath_disk(a), i;
    if (n == 0 || kam_devpath_disk(b) != n)
        return 0;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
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

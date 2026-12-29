/* KAM LZX decoder, written from the format description in [MS-PATCH] and the
 * differences that the WIM format has: the window is one piece of 32KB, a
 * block has 1 bit for the usual size, and calls of x86 code are always
 * translated. */

#include "kam/lzx.h"

#define KAM_LZX_VERBATIM 1u
#define KAM_LZX_ALIGNED 2u
#define KAM_LZX_STORED 3u
#define KAM_LZX_X86_SIZE 12000000

/* ---------------- bits ---------------- */

static void kam_lzx_fill(kam_lzx_t *z) {
    while (z->have <= 16) {
        kam_u32 word = 0;
        if (z->at + 2 <= z->len)
            word = (kam_u32)z->in[z->at] | (kam_u32)z->in[z->at + 1] << 8;
        else if (z->at > z->len + 2) /* the last symbol may look further */
            z->broken = 1;
        z->at += 2;
        z->bits |= word << (16 - z->have);
        z->have += 16;
    }
}

static kam_u32 kam_lzx_bits(kam_lzx_t *z, kam_u32 n) {
    kam_u32 v;
    if (n == 0)
        return 0;
    if (z->have < n)
        kam_lzx_fill(z);
    v = z->bits >> (32 - n);
    z->bits <<= n;
    z->have -= n;
    return v;
}

/* ---------------- codes ---------------- */

/* Make the code from the length of each symbol. */
static void kam_lzx_code(kam_lzx_t *z, kam_lzx_code_t *c, const kam_u8 *len,
                         kam_u32 n) {
    kam_u32 at[17], i, room = 1, used = 0;
    for (i = 0; i <= 16; i++)
        c->count[i] = 0;
    for (i = 0; i < n; i++)
        c->count[len[i]]++;
    c->count[0] = 0;
    for (i = 1; i <= 16; i++) {
        room = room * 2;
        if (c->count[i] > room) {
            z->broken = 1;
            return;
        }
        room -= c->count[i];
        at[i] = used;
        used += c->count[i];
    }
    for (i = 0; i < n; i++) {
        if (len[i])
            c->symbol[at[len[i]]++] = (kam_u16)i;
    }
}

static kam_u32 kam_lzx_symbol(kam_lzx_t *z, const kam_lzx_code_t *c) {
    kam_u32 code = 0, first = 0, base = 0, i;
    for (i = 1; i <= 16 && !z->broken; i++) {
        code = code << 1 | kam_lzx_bits(z, 1);
        if (code - first < c->count[i])
            return c->symbol[base + code - first];
        base += c->count[i];
        first = (first + c->count[i]) << 1;
    }
    z->broken = 1;
    return 0;
}

/* One step of a list of lengths: run becomes how many get the new one. */
static kam_u8 kam_lzx_step(kam_lzx_t *z, kam_u8 before, kam_u32 *run) {
    kam_u32 s = kam_lzx_symbol(z, &z->small);
    *run = 1;
    if (s == 17) {
        *run = 4 + kam_lzx_bits(z, 4);
        return 0;
    }
    if (s == 18) {
        *run = 20 + kam_lzx_bits(z, 5);
        return 0;
    }
    if (s == 19) {
        *run = 4 + kam_lzx_bits(z, 1);
        s = kam_lzx_symbol(z, &z->small);
        if (s > 16)
            z->broken = 1;
    }
    return (kam_u8)((before + 17 - s % 17) % 17);
}

/* The lengths are stored as differences to those of the block before. */
static void kam_lzx_lengths(kam_lzx_t *z, kam_u8 *len, kam_u32 n) {
    kam_u8 pre[20];
    kam_u32 i = 0;
    for (; i < 20; i++)
        pre[i] = (kam_u8)kam_lzx_bits(z, 4);
    kam_lzx_code(z, &z->small, pre, 20);
    for (i = 0; i < n && !z->broken;) {
        kam_u32 run;
        kam_u8 v = kam_lzx_step(z, len[i], &run);
        for (; run > 0 && i < n; run--)
            len[i++] = v;
        if (run > 0)
            z->broken = 1;
    }
}

/* ---------------- blocks ---------------- */

static kam_u32 kam_lzx_old(kam_lzx_t *z, kam_u32 slot) {
    kam_u32 d = z->old[slot];
    z->old[slot] = z->old[0];
    z->old[0] = d;
    return d;
}

/* The distance for a range above the three that repeat an old one. */
static kam_u32 kam_lzx_distance(kam_lzx_t *z, kam_u32 slot, int aligned) {
    kam_u32 extra = slot < 4 ? 0 : slot / 2 - 1;
    kam_u32 base = slot < 4 ? slot : (2 + slot % 2) << extra;
    kam_u32 d;
    if (aligned && extra >= 3) {
        d = kam_lzx_bits(z, extra - 3) << 3;
        d += kam_lzx_symbol(z, &z->small);
    } else {
        d = kam_lzx_bits(z, extra);
    }
    z->old[2] = z->old[1];
    z->old[1] = z->old[0];
    z->old[0] = base + d - 2;
    return z->old[0];
}

/* Copy from what is there already. Returns the new end. */
static kam_usize kam_lzx_match(kam_lzx_t *z, kam_u32 s, int aligned,
                               kam_u8 *out, kam_usize pos, kam_usize end) {
    kam_u32 len = (s & 7u) + 2, slot = s >> 3, d;
    if ((s & 7u) == 7)
        len += kam_lzx_symbol(z, &z->longer);
    d = slot < 3 ? kam_lzx_old(z, slot) : kam_lzx_distance(z, slot, aligned);
    if (d == 0 || d > pos || len > end - pos)
        z->broken = 1;
    for (; len > 0 && !z->broken; len--, pos++)
        out[pos] = out[pos - d];
    return pos;
}

static void kam_lzx_packed(kam_lzx_t *z, int aligned, kam_u8 *out,
                           kam_usize pos, kam_usize end) {
    kam_u8 len[8];
    kam_u32 i;
    for (i = 0; aligned && i < 8; i++)
        len[i] = (kam_u8)kam_lzx_bits(z, 3);
    kam_lzx_lengths(z, z->main_len, 256);
    kam_lzx_lengths(z, z->main_len + 256, KAM_LZX_MAIN - 256);
    kam_lzx_code(z, &z->main, z->main_len, KAM_LZX_MAIN);
    kam_lzx_lengths(z, z->long_len, KAM_LZX_LONG);
    kam_lzx_code(z, &z->longer, z->long_len, KAM_LZX_LONG);
    if (aligned)
        kam_lzx_code(z, &z->small, len, 8);
    while (pos < end && !z->broken) {
        kam_u32 s = kam_lzx_symbol(z, &z->main);
        if (s < 256)
            out[pos++] = (kam_u8)s;
        else
            pos = kam_lzx_match(z, s - 256, aligned, out, pos, end);
    }
}

/* Bytes as they are. They start at a multiple of 16 bits, and there are
 * always 1 to 16 bits before them. */
static void kam_lzx_stored(kam_lzx_t *z, kam_u8 *out, kam_usize pos,
                           kam_usize end) {
    kam_usize i;
    z->at -= z->have / 16 * 2;
    z->at += z->have % 16 ? 0 : 2;
    z->bits = z->have = 0;
    if (z->at > z->len || z->len - z->at < 12 ||
        z->len - z->at - 12 < end - pos) {
        z->broken = 1;
        return;
    }
    for (i = 0; i < 3; i++, z->at += 4)
        z->old[i] = (kam_u32)z->in[z->at] | (kam_u32)z->in[z->at + 1] << 8 |
                    (kam_u32)z->in[z->at + 2] << 16 |
                    (kam_u32)z->in[z->at + 3] << 24;
    for (i = pos; i < end; i++)
        out[i] = z->in[z->at++];
    z->at += (end - pos) & 1u;
}

static void kam_lzx_block(kam_lzx_t *z, kam_u32 kind, kam_u8 *out,
                          kam_usize pos, kam_usize end) {
    if (kind == KAM_LZX_STORED)
        kam_lzx_stored(z, out, pos, end);
    else if (kind == KAM_LZX_VERBATIM || kind == KAM_LZX_ALIGNED)
        kam_lzx_packed(z, kind == KAM_LZX_ALIGNED, out, pos, end);
    else
        z->broken = 1;
}

/* The packer made the targets of calls absolute, because they repeat then. */
static void kam_lzx_calls(kam_u8 *p, kam_usize n) {
    kam_usize i = 0, k;
    while (i + 10 < n) {
        kam_i32 v;
        if (p[i] != 0xE8) {
            i++;
            continue;
        }
        v = (kam_i32)((kam_u32)p[i + 1] | (kam_u32)p[i + 2] << 8 |
                      (kam_u32)p[i + 3] << 16 | (kam_u32)p[i + 4] << 24);
        if (v >= -(kam_i32)i && v < KAM_LZX_X86_SIZE) {
            kam_u32 w = (kam_u32)v + (v >= 0 ? 0u - (kam_u32)i
                                             : (kam_u32)KAM_LZX_X86_SIZE);
            for (k = 0; k < 4; k++)
                p[i + 1 + k] = (kam_u8)(w >> (8 * k));
        }
        i += 5;
    }
}

int kam_lzx_unpack(kam_lzx_t *z, const kam_u8 *in, kam_usize len, kam_u8 *out,
                   kam_usize n) {
    kam_usize pos = 0, i;
    for (i = 0; i < sizeof(*z); i++)
        ((kam_u8 *)z)[i] = 0;
    z->in = in;
    z->len = len;
    z->old[0] = z->old[1] = z->old[2] = 1;
    while (pos < n && !z->broken) {
        kam_u32 kind = kam_lzx_bits(z, 3);
        kam_usize size = kam_lzx_bits(z, 1) ? KAM_LZX_CHUNK
                                            : kam_lzx_bits(z, 16);
        if (size == 0 || size > n - pos)
            return 1;
        kam_lzx_block(z, kind, out, pos, pos + size);
        pos += size;
    }
    if (z->broken)
        return 1;
    kam_lzx_calls(out, n);
    return 0;
}

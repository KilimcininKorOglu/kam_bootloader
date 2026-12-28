/* cryptimg: what a boot test needs to know and to change inside of an
 * encrypted image, whose volume key is known (tests/mkfixtures.py).
 *
 * cryptimg IMAGE KEY OFFSET OUT       write the plain data from the byte
 *                                     OFFSET on
 * cryptimg IMAGE KEY OFFSET OUT PLAIN write IMAGE with this data instead
 * cryptimg - KEY - OUT                write what the key looks like in memory
 *                                     while a disk is open
 *
 * KEY is a file with 64 bytes: AES-256 in XTS mode, sectors of 512 bytes. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kam/crypt.h"
#include "inner.h"

#define SECTOR 512u

static void die(const char *what) {
    fprintf(stderr, "cryptimg: %s\n", what);
    exit(1);
}

static kam_u8 *load(const char *path, size_t *size) {
    FILE *f = fopen(path, "rb");
    kam_u8 *p;
    long n = 0;
    if (!f || fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET))
        die("cannot open a file");
    p = malloc((size_t)n + 1);
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n || fclose(f))
        die("cannot read a file");
    *size = (size_t)n;
    return p;
}

static void store(const char *path, const void *data, size_t size) {
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(data, 1, size, f) != size || fclose(f))
        die("cannot write");
}

/* One block with one of the two keys of x. */
static void encrypt_block(unsigned rounds, const kam_u64 *key,
                          unsigned char *p) {
    uint32_t w[4];
    uint64_t q[8] = {0};
    br_range_dec32le(w, 4, p);
    br_aes_ct64_interleave_in(&q[0], &q[4], w);
    br_aes_ct64_ortho(q);
    br_aes_ct64_bitslice_encrypt(rounds, (const uint64_t *)key, q);
    br_aes_ct64_ortho(q);
    br_aes_ct64_interleave_out(w, q[0], q[4]);
    br_range_enc32le(p, w, 4);
}

/* The loader only decrypts. This is the way back, block by block. */
static void encrypt(const kam_xts_t *x, kam_u8 *p, kam_u64 number) {
    unsigned char t[16] = {0};
    size_t at;
    int i;
    for (i = 0; i < 8; i++)
        t[i] = (unsigned char)(number >> i * 8);
    encrypt_block(x->rounds, x->tweak, t);
    for (at = 0; at < SECTOR; at += 16) {
        int carry = 0;
        for (i = 0; i < 16; i++)
            p[at + (size_t)i] ^= t[i];
        encrypt_block(x->rounds, x->data, p + at);
        for (i = 0; i < 16; i++) {
            int next = t[i] >> 7;
            p[at + (size_t)i] ^= t[i];
            t[i] = (unsigned char)(t[i] << 1 | carry);
            carry = next;
        }
        if (carry)
            t[0] ^= 0x87;
    }
}

int main(int argc, char **argv) {
    size_t size, key_size, plain_size, offset, at;
    kam_u8 *image, *key, *plain;
    kam_xts_t x;
    if (argc < 5)
        die("usage: cryptimg IMAGE KEY OFFSET OUT [PLAIN]");
    key = load(argv[2], &key_size);
    if (key_size != 64 || !kam_xts_init(&x, key, 64))
        die("the key must have 64 bytes");
    if (strcmp(argv[1], "-") == 0) {
        store(argv[4], x.data, sizeof(x.data));
        return 0;
    }
    image = load(argv[1], &size);
    offset = strtoul(argv[3], NULL, 0);
    if (offset >= size || (size - offset) % SECTOR)
        die("the offset is not in the image");
    if (argc == 5) {
        kam_xts_decrypt(&x, image + offset, size - offset, SECTOR, 0, 1);
        store(argv[4], image + offset, size - offset);
        return 0;
    }
    plain = load(argv[5], &plain_size);
    if (plain_size != size - offset)
        die("the plain data has another size");
    for (at = 0; at < plain_size; at += SECTOR)
        encrypt(&x, plain + at, at / SECTOR);
    memcpy(image + offset, plain, plain_size);
    store(argv[4], image, size);
    return 0;
}

#!/usr/bin/env python3
"""fill_image.py: unpack a disk image of tests/images, or take a plain one,
and put real files in the place of its placeholders (fixture_tree.py), block
by block. So a boot test needs no tool that can write the file system.
Usage: fill_image.py IMAGE[.xz] OUT NAME=FILE...
The name EFI is the boot image for UEFI of an ISO.
"""
import lzma
import struct
import sys

from fixture_tree import FILLS, fill

BLOCK = 4096
SECTOR = 2048  # of an ISO
TEXT = ('.INI', '.cfg')


def replace(image: bytearray, name: str, data: bytes) -> None:
    old = fill(name)
    if len(data) > len(old):
        raise SystemExit(f'fill_image: {name} has room for {len(old)} bytes, '
                         f'not {len(data)}')
    data = data.ljust(len(old), b'\n' if name.endswith(TEXT) else b'\0')
    for i in range(0, len(old), BLOCK):
        block = old[i:i + BLOCK]
        at = image.find(block)
        if at < 0 or image.find(block, at + 1) >= 0:
            raise SystemExit(f'fill_image: {name} is not in the image once')
        image[at:at + BLOCK] = data[i:i + BLOCK]


def both(n: int) -> bytes:
    return struct.pack('<I', n) + struct.pack('>I', n)


def resize(image: bytearray, name: str, size: int) -> None:
    """Give the file its true size in an ISO, where each directory record has
    it in both byte orders. shim refuses a signed file with bytes behind it."""
    if image[32769:32774] != b'CD001' or name.endswith(TEXT):
        return
    old = both(len(fill(name)))
    if image.count(old) != 2:  # the tree of Rock Ridge, that of Joliet
        raise SystemExit(f'fill_image: {name} has no two records')
    image[:] = image.replace(old, both(size))


def add_efi(image: bytearray, data: bytes) -> None:
    """Put the boot image behind the ISO and tell its El Torito catalog."""
    catalog = SECTOR * struct.unpack_from('<I', image, 17 * SECTOR + 71)[0]
    if image[catalog + 64:catalog + 66] != b'\x91\xef':
        raise SystemExit('fill_image: the ISO has no boot image for UEFI')
    image.extend(bytes(-len(image) % SECTOR))
    struct.pack_into('<HI', image, catalog + 96 + 6, len(data) // 512,
                     len(image) // SECTOR)
    image.extend(data)
    image[16 * SECTOR + 80:16 * SECTOR + 88] = both(len(image) // SECTOR)


def put(image: bytearray, name: str, path: str) -> None:
    with open(path, 'rb') as f:
        data = f.read()
    if name == 'EFI':
        add_efi(image, data)
        return
    if name not in FILLS:
        raise SystemExit(f'fill_image: no placeholder {name}')
    resize(image, name, len(data))
    replace(image, name, data)


def main() -> None:
    packed = sys.argv[1].endswith('.xz')
    with (lzma.open if packed else open)(sys.argv[1], 'rb') as f:
        image = bytearray(f.read())
    for arg in sys.argv[3:]:
        put(image, *arg.split('=', 1))
    with open(sys.argv[2], 'wb') as f:
        f.write(image)


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""fill_image.py: unpack a disk image of tests/images, or take a plain one,
and put real files in the place of its placeholders (fixture_tree.py), block
by block. So a boot test needs no tool that can write the file system.
Usage: fill_image.py IMAGE[.xz] OUT NAME=FILE...
"""
import lzma
import sys

from fixture_tree import FILLS, fill

BLOCK = 4096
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


def main() -> None:
    packed = sys.argv[1].endswith('.xz')
    with (lzma.open if packed else open)(sys.argv[1], 'rb') as f:
        image = bytearray(f.read())
    for arg in sys.argv[3:]:
        name, path = arg.split('=', 1)
        if name not in FILLS:
            raise SystemExit(f'fill_image: no placeholder {name}')
        with open(path, 'rb') as f:
            replace(image, name, f.read())
    with open(sys.argv[2], 'wb') as f:
        f.write(image)


if __name__ == '__main__':
    main()

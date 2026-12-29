#!/usr/bin/env python3
"""fill_win.py: put real files in the place of the large placeholders of an
image (fixture_tree.marks), block by block.
Usage: fill_win.py IMAGE.xz OUT NAME=FILE...
"""
import lzma
import re
import sys
from typing import Dict

BLOCK = 2048


def marks(image: bytearray, name: str) -> Dict[int, int]:
    """The place of each block of a placeholder."""
    found: Dict[int, int] = {}
    for m in re.finditer(rb'KAM-MARK ' + re.escape(name.encode()) +
                         rb' (\d+) \.', image):
        number = int(m[1])
        if number in found or m.start() % 512:
            raise SystemExit(f'fill_win: block {number} of {name} is not in '
                             'the image once')
        found[number] = m.start()
    return found


def put(image: bytearray, name: str, path: str) -> None:
    with open(path, 'rb') as f:
        data = f.read()
    data += bytes(-len(data) % BLOCK)
    places = marks(image, name)
    if len(data) // BLOCK > len(places):
        raise SystemExit(f'fill_win: {path} is too large for {name}')
    for i in range(len(data) // BLOCK):
        image[places[i]:places[i] + BLOCK] = data[i * BLOCK:(i + 1) * BLOCK]


def main() -> None:
    with lzma.open(sys.argv[1], 'rb') as f:
        image = bytearray(f.read())
    for arg in sys.argv[3:]:
        put(image, *arg.split('=', 1))
    with open(sys.argv[2], 'wb') as out:
        out.write(image)


if __name__ == '__main__':
    main()

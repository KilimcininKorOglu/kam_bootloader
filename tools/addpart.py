#!/usr/bin/env python3
"""addpart.py: append a file system image to an MBR disk image as its next
primary partition, on a 1MB boundary. The disk file is changed in place.
Usage: addpart.py DISK VOLUME [--type 0x83]
"""
import argparse
import os
import struct
import sys
from typing import Optional

SECTOR = 512
ALIGN = 2048
TABLE = 446


def free_slot(mbr: bytes) -> Optional[int]:
    """Offset of the first unused table entry, or None."""
    for at in range(TABLE, TABLE + 64, 16):
        if mbr[at + 4] == 0:
            return at
    return None


def problem(mbr: bytes, volume: bytes) -> Optional[str]:
    if len(mbr) != SECTOR or mbr[510:512] != b'\x55\xAA':
        return 'the disk has no MBR'
    if free_slot(mbr) is None:
        return 'the disk has four partitions already'
    if not volume or len(volume) % SECTOR:
        return 'the volume must be a whole number of sectors'
    return None


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('disk')
    ap.add_argument('volume')
    ap.add_argument('--type', type=lambda s: int(s, 0), default=0x83)
    a = ap.parse_args()
    if not os.path.isfile(a.disk):
        print(f'addpart: {a.disk} is no disk image file', file=sys.stderr)
        return 1
    with open(a.volume, 'rb') as f:
        volume = f.read()
    with open(a.disk, 'r+b') as f:
        mbr = f.read(SECTOR)
        why = problem(mbr, volume)
        if why:
            print(f'addpart: {why}', file=sys.stderr)
            return 1
        end = f.seek(0, os.SEEK_END)
        start = -(-end // (ALIGN * SECTOR)) * ALIGN
        f.seek(start * SECTOR)
        f.write(volume)
        f.seek(free_slot(mbr) or TABLE)
        f.write(struct.pack('<B3sB3sII', 0, b'\xFF\xFF\xFF', a.type,
                            b'\xFF\xFF\xFF', start, len(volume) // SECTOR))
    print(f'addpart: {a.disk}: {a.volume} at sector {start}')
    return 0


if __name__ == '__main__':
    sys.exit(main())

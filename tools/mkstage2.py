#!/usr/bin/env python3
"""mkstage2.py: put the BIOS part of KAM together.

  0x0000: stage2.asm (2KB), its last 64 bytes name the KAM.INI volume
  0x0800: the loader below 1MB (src/bios/load.c), padded
  0x4000: the main program with its header (include/kam/bios_core.h)

The file goes on the disk as it is. mbr.bin holds the sector it starts at.
Usage: mkstage2.py --tramp tramp.bin --load load.bin --core core.bin
                   --out stage2.bin
"""
import argparse
import struct
import sys
import zlib
from typing import Optional

TRAMP_BYTES = 2048
LOADER_BYTES = 16384
HEADER_BYTES = 32
CRC_AT = 16


def read_file(path: str) -> bytes:
    with open(path, 'rb') as f:
        return f.read()


def problem(tramp: bytes, load: bytes, core: bytes) -> Optional[str]:
    if len(tramp) != TRAMP_BYTES:
        return f'the trampoline must be {TRAMP_BYTES} bytes'
    if len(tramp) + len(load) > LOADER_BYTES:
        return f'trampoline and loader must fit {LOADER_BYTES} bytes'
    if core[:8] != b'KAMCORE1' or len(core) <= HEADER_BYTES:
        return 'the main program has no header'
    size, memory = struct.unpack_from('<II', core, 8)
    if not HEADER_BYTES < len(core) <= size <= memory:
        return 'the main program does not have the size in its header'
    return None


def build(tramp: bytes, load: bytes, core: bytes) -> bytes:
    """objcopy leaves out zeros at the end, the header counts them."""
    program = bytearray(core.ljust(struct.unpack_from('<I', core, 8)[0],
                                   b'\0'))
    struct.pack_into('<I', program, CRC_AT,
                     zlib.crc32(program[HEADER_BYTES:]))
    return (tramp + load).ljust(LOADER_BYTES, b'\0') + bytes(program)


def main() -> int:
    ap = argparse.ArgumentParser()
    for name in ('--tramp', '--load', '--core', '--out'):
        ap.add_argument(name, required=True)
    a = ap.parse_args()
    parts = [read_file(p) for p in (a.tramp, a.load, a.core)]
    why = problem(*parts)
    if why:
        print(f'mkstage2: {why}', file=sys.stderr)
        return 1
    image = build(*parts)
    with open(a.out, 'wb') as f:
        f.write(image)
    print(f'mkstage2: {a.out} ({len(image)} bytes, '
          f'loader {TRAMP_BYTES + len(parts[1])} of {LOADER_BYTES})')
    return 0


if __name__ == '__main__':
    sys.exit(main())

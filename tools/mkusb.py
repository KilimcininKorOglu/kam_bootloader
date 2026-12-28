#!/usr/bin/env python3
"""mkusb.py: build a bootable USB stick image for KAM.

  LBA 0:     MBR: boot code of mbr.bin + partition table + 0xAA55
  LBA 1-60:  stage2.bin (BIOS loads it from absolute LBAs)
  LBA 2048:  FAT volume (partition 1, bootable, type 0x0E)

BIOS and UEFI read the same volume: UEFI starts EFI/BOOT/BOOTX64.EFI from
it, the BIOS path reads KAM/KAM.INI and the kernels.
Usage: mkusb.py --mbr mbr.bin --stage2 stage2.bin --esp esp.img --out usb.img
esp.img is a plain FAT volume: mkesp.py --superfloppy.
"""
import argparse
import os
import struct
import sys
from typing import Optional

SECTOR = 512
PART_START = 2048
MBR_CODE = 440  # the disk signature follows
STAGE2_SECTORS = 60


def read_file(path: str) -> bytes:
    with open(path, "rb") as f:
        return f.read()


def is_fat_volume(vol: bytes) -> bool:
    return (len(vol) >= SECTOR and len(vol) % SECTOR == 0 and
            vol[510:512] == b"\x55\xAA" and
            (vol[54:57] == b"FAT" or vol[82:85] == b"FAT"))


def input_problem(mbr: bytes, stage2: bytes, esp: bytes) -> Optional[str]:
    if len(mbr) != SECTOR or mbr[510:512] != b"\x55\xAA":
        return "mbr must be a 512B signed sector"
    if any(mbr[MBR_CODE:510]):
        return "mbr code is longer than 440 bytes and would hit the table"
    if len(stage2) > STAGE2_SECTORS * SECTOR:
        return f"stage2 must fit {STAGE2_SECTORS} sectors"
    if not is_fat_volume(esp):
        return "esp must be a plain FAT volume (mkesp.py --superfloppy)"
    return None


def build(mbr: bytes, stage2: bytes, esp: bytes) -> bytes:
    start = PART_START * SECTOR
    img = bytearray(start + len(esp))
    img[0:SECTOR] = mbr
    struct.pack_into("<I", img, 440, 0x4B414D21)  # disk signature
    # Active, FAT16 LBA, CHS values that say "use the LBA fields".
    struct.pack_into("<B3sB3sII", img, 446, 0x80, b"\xFF\xFF\xFF", 0x0E,
                     b"\xFF\xFF\xFF", PART_START, len(esp) // SECTOR)
    img[SECTOR:SECTOR + len(stage2)] = stage2
    img[start:] = esp
    struct.pack_into("<I", img, start + 28, PART_START)  # hidden sectors
    return bytes(img)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--mbr", required=True)
    ap.add_argument("--stage2", required=True)
    ap.add_argument("--esp", required=True)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    parts = [read_file(p) for p in (a.mbr, a.stage2, a.esp)]
    problem = input_problem(*parts)
    if problem:
        print(f"mkusb: {problem}", file=sys.stderr)
        return 1
    img = build(*parts)
    os.makedirs(os.path.dirname(a.out) or ".", exist_ok=True)
    with open(a.out, "wb") as f:
        f.write(img)
    print(f"mkusb: {a.out} ({len(img)//1024//1024}MB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

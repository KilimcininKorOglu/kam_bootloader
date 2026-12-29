#!/usr/bin/env python3
"""mkusb.py: build a bootable USB stick image for KAM.

  LBA 0:     MBR: boot code of mbr.bin + partition table + 0xAA55
  LBA 1:     stage2.bin, in the gap before the first partition
  LBA 2048:  FAT volume (partition 1, bootable, type 0x0E)

With --gpt the disk has a GUID partition table. Its tables fill the gap, so
stage2.bin gets a BIOS boot partition of its own:

  LBA 0:     MBR: boot code + protective partition
  LBA 1-33:  partition table, with a copy at the end of the disk
  LBA 2048:  BIOS boot partition with stage2.bin
  LBA 4096:  FAT volume (EFI system partition)

BIOS and UEFI read the same volume: UEFI starts EFI/BOOT/BOOTX64.EFI from
it, the BIOS path reads KAM/KAM.INI and the kernels.
Usage: mkusb.py --mbr mbr.bin --stage2 stage2.bin --esp esp.img --out usb.img
                [--gpt] [--config-volume UUID-OR-LABEL] [--keyboard LAYOUT]
esp.img is a plain FAT volume: mkesp.py --superfloppy.
"""
import argparse
import os
import struct
import sys
import uuid
import zlib
from typing import Optional

SECTOR = 512
PART_START = 2048
STAGE2_LBA_AT = 432  # in mbr.asm
MBR_CODE = 440  # the disk signature follows
VOLUME_AT = 2048 - 64  # in stage2.asm
VOLUME_BYTES = 64
KEYBOARD_BYTES = 16  # before the volume
GPT_ENTRIES = 128
GPT_TAIL = 33  # sectors of the copy
TYPE_BIOS_BOOT = '21686148-6449-6E6F-744E-656564454649'
TYPE_ESP = 'C12A7328-F81F-11D2-BA4B-00A0C93EC93B'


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
    if len(stage2) > (PART_START - 1) * SECTOR:
        return "stage2 does not fit before the first partition"
    if not is_fat_volume(esp):
        return "esp must be a plain FAT volume (mkesp.py --superfloppy)"
    return None


def put_boot_code(img: bytearray, mbr: bytes, stage2: bytes,
                  lba: int) -> None:
    img[0:SECTOR] = mbr
    struct.pack_into("<Q", img, STAGE2_LBA_AT, lba)
    struct.pack_into("<I", img, MBR_CODE, 0x4B414D21)  # disk signature
    img[lba * SECTOR:lba * SECTOR + len(stage2)] = stage2


def put_partition(img: bytearray, active: int, kind: int, start: int,
                  count: int) -> None:
    """First MBR entry, with CHS values that say "use the LBA fields"."""
    struct.pack_into("<B3sB3sII", img, 446, active, b"\xFF\xFF\xFF", kind,
                     b"\xFF\xFF\xFF", start, count)


def put_volume(img: bytearray, start: int, esp: bytes) -> None:
    img[start * SECTOR:start * SECTOR + len(esp)] = esp
    struct.pack_into("<I", img, start * SECTOR + 28, start)  # hidden sectors


def build_mbr(mbr: bytes, stage2: bytes, esp: bytes) -> bytes:
    img = bytearray(PART_START * SECTOR + len(esp))
    put_boot_code(img, mbr, stage2, 1)
    put_partition(img, 0x80, 0x0E, PART_START, len(esp) // SECTOR)
    put_volume(img, PART_START, esp)
    return bytes(img)


def gpt_entry(kind: str, n: int, start: int, end: int, name: str) -> bytes:
    return struct.pack("<16s16sQQQ72s", uuid.UUID(kind).bytes_le,
                       uuid.UUID(int=0x4B414D << 96 | n).bytes_le, start,
                       end, 0, name.encode("utf-16-le"))


def gpt_header(own: int, other: int, table: int, last: int,
               entries: bytes) -> bytes:
    """UEFI specification 5.3.2. The checksum counts itself as zero."""
    def pack(crc: int) -> bytes:
        return struct.pack("<8sIIIIQQQQ16sQIII", b"EFI PART", 0x10000, 92,
                           crc, 0, own, other, 34, last - GPT_TAIL,
                           uuid.UUID(int=0x4B414D << 96).bytes_le, table,
                           GPT_ENTRIES, 128, zlib.crc32(entries))
    return pack(zlib.crc32(pack(0)))


def build_gpt(mbr: bytes, stage2: bytes, esp: bytes) -> bytes:
    start = PART_START * 2
    end = start + len(esp) // SECTOR
    last = end + GPT_TAIL - 1
    entries = (gpt_entry(TYPE_BIOS_BOOT, 1, PART_START, start - 1, "KAM") +
               gpt_entry(TYPE_ESP, 2, start, end - 1, "ESP")).ljust(
                   GPT_ENTRIES * 128, b"\0")
    img = bytearray((last + 1) * SECTOR)
    put_boot_code(img, mbr, stage2, PART_START)
    put_partition(img, 0, 0xEE, 1, last)
    put_volume(img, start, esp)
    for own, other, table in ((1, last, 2), (last, 1, end)):
        head = gpt_header(own, other, table, last, entries)
        img[own * SECTOR:own * SECTOR + len(head)] = head
        img[table * SECTOR:table * SECTOR + len(entries)] = entries
    return bytes(img)


def with_volume(stage2: bytes, name: str) -> bytes:
    """The volume that KAM.INI must come from, ended by a zero byte."""
    raw = name.encode("utf-8")
    if len(raw) >= VOLUME_BYTES:
        raise ValueError("the volume name is too long")
    return (stage2[:VOLUME_AT] + raw.ljust(VOLUME_BYTES, b"\0") +
            stage2[VOLUME_AT + VOLUME_BYTES:])


def with_keyboard(stage2: bytes, name: str) -> bytes:
    """The keyboard layout for a passphrase that comes before KAM.INI."""
    raw = name.encode("ascii")
    if len(raw) >= KEYBOARD_BYTES:
        raise ValueError("the name of the keyboard layout is too long")
    at = VOLUME_AT - KEYBOARD_BYTES
    return stage2[:at] + raw.ljust(KEYBOARD_BYTES, b"\0") + stage2[VOLUME_AT:]


def parse_args() -> argparse.Namespace:
    ap = argparse.ArgumentParser()
    ap.add_argument("--mbr", required=True)
    ap.add_argument("--stage2", required=True)
    ap.add_argument("--esp", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--gpt", action="store_true",
                    help="GUID partition table with a BIOS boot partition")
    ap.add_argument("--config-volume", default="",
                    help="UUID or label: the BIOS path reads KAM.INI from "
                    "this volume and no other")
    ap.add_argument("--keyboard", default="",
                    help="keyboard layout of the BIOS path, as in KAM.INI")
    return ap.parse_args()


def main() -> int:
    a = parse_args()
    mbr, stage2, esp = [read_file(p) for p in (a.mbr, a.stage2, a.esp)]
    problem = input_problem(mbr, stage2, esp)
    if problem:
        print(f"mkusb: {problem}", file=sys.stderr)
        return 1
    if a.config_volume:
        stage2 = with_volume(stage2, a.config_volume)
    if a.keyboard:
        stage2 = with_keyboard(stage2, a.keyboard)
    img = (build_gpt if a.gpt else build_mbr)(mbr, stage2, esp)
    os.makedirs(os.path.dirname(a.out) or ".", exist_ok=True)
    with open(a.out, "wb") as f:
        f.write(img)
    print(f"mkusb: {a.out} ({len(img)//1024//1024}MB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

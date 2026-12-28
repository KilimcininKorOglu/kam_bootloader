#!/usr/bin/env python3
"""mkiso.py: build a minimal read-only ISO9660 test image for KAM.
Layout (2048-byte sectors):
  LBA 16: Primary Volume Descriptor (root dir at LBA 20)
  LBA 17: Boot Record (El Torito catalog at LBA 19)
  LBA 18: Terminator
  LBA 19: El Torito catalog (validation + one bootable no-emulation entry)
  LBA 20: root directory ('.', '..', 'HELLO.TXT;1' at LBA 22)
  LBA 21: boot image (1 sector, 'KAM-BOOT-IMG' marker)
  LBA 22: HELLO.TXT contents ('hello from iso')
  LBA 23: path table, little-endian
  LBA 24: path table, big-endian
With --bootable the catalog points at these instead of LBA 21:
  LBA 25: BIOS boot sector
  LBA 26: BIOS stage2, the file KAM.BIN
  then:   FAT volume, the UEFI boot image. The BIOS path reads it too.
Usage: mkiso.py --out build/test.iso
"""
import argparse
import struct
import sys
from typing import Optional

SECTOR = 2048
ROOT_LBA = 20
BOOT_LBA = 21
FILE_LBA = 22
PATH_L_LBA = 23
PATH_M_LBA = 24
PLAIN_SECTORS = 25
MBR_LBA = 25
STAGE2_LBA = 26
STAGE2_LBA_AT = 432  # in mbr.asm
FILE_DATA = b"hello from iso"
NO_DATE = b"0" * 16 + b"\x00"


def fix(data: bytes, n: int, fill: bytes = b"\x00") -> bytes:
    """Pad/truncate to exactly n bytes."""
    return data[:n].ljust(n, fill)


def both16(v: int) -> bytes:
    return struct.pack("<H", v) + struct.pack(">H", v)


def both32(v: int) -> bytes:
    return struct.pack("<I", v) + struct.pack(">I", v)


def dir_record(extent: int, size: int, flags: int, name: bytes) -> bytes:
    """ECMA-119 9.1: 33 fixed bytes, the name, a pad byte to an even size."""
    r = bytearray()
    r += b"\x00"          # length (patched later)
    r += b"\x00"          # ext attr len
    r += both32(extent)
    r += both32(size)
    r += b"\x00" * 7      # date
    r += bytes([flags])
    r += b"\x00"          # unit size
    r += b"\x00"          # gap size
    r += both16(1)        # volume sequence number
    r += bytes([len(name)])
    r += name
    if len(name) % 2 == 0:
        r += b"\x00"
    r[0] = len(r)
    return bytes(r)


def path_table(order: str) -> bytes:
    """One entry: the root directory, its own parent (ECMA-119 9.4)."""
    return struct.pack(order + "BBIH", 1, 0, ROOT_LBA, 1) + b"\x00\x00"


def volume_descriptor(sectors: int) -> bytes:
    pvd = bytearray(SECTOR)
    pvd[0:7] = b"\x01CD001\x01"
    pvd[8:40] = fix(b"KAM", 32, b" ")            # system id
    pvd[40:72] = fix(b"KAM_TEST_ISO", 32, b" ")  # volume id
    pvd[80:88] = both32(sectors)
    pvd[120:124] = both16(1)                     # volume set size
    pvd[124:128] = both16(1)                     # volume sequence number
    pvd[128:132] = both16(SECTOR)                # logical block size
    pvd[132:140] = both32(len(path_table("<")))
    struct.pack_into("<I", pvd, 140, PATH_L_LBA)
    struct.pack_into(">I", pvd, 148, PATH_M_LBA)
    pvd[156:190] = dir_record(ROOT_LBA, SECTOR, 2, b"\x00")
    pvd[190:813] = b" " * 623                    # ids and file names
    pvd[813:881] = NO_DATE * 4
    pvd[881] = 1                                 # file structure version
    return bytes(pvd)


def boot_record() -> bytes:
    br = bytearray(SECTOR)
    br[0:7] = b"\x00CD001\x01"
    br[7:39] = fix(b"EL TORITO SPECIFICATION", 32)
    struct.pack_into("<I", br, 71, 19)
    return bytes(br)


def boot_entry(sectors: int, lba: int) -> bytes:
    """Bootable, no emulation."""
    return struct.pack("<BBHBBHI", 0x88, 0, 0, 0, 0, sectors, lba).ljust(
        32, b"\x00")


def catalog(boot_lba: int, efi_sectors: int = 0, efi_lba: int = 0) -> bytes:
    """Validation entry, x86 entry, and an EFI section when it has one."""
    head = bytearray(32)
    head[0] = 1
    head[4:28] = fix(b"KAM TEST CATALOG", 24)
    struct.pack_into("<H", head, 30, 0xAA55)
    struct.pack_into("<H", head, 28,
                     -sum(struct.unpack("<16H", head)) & 0xFFFF)
    cat = bytes(head) + boot_entry(1, boot_lba)
    if efi_sectors:
        section = struct.pack("<BBH", 0x91, 0xEF, 1).ljust(32, b"\x00")
        cat += section + boot_entry(efi_sectors, efi_lba)
    return cat


def put(img: bytearray, lba: int, data: bytes) -> None:
    img[lba * SECTOR:lba * SECTOR + len(data)] = data


def build(sectors: int, cat: bytes, more: bytes = b"") -> bytearray:
    """more: directory records after HELLO.TXT."""
    img = bytearray(sectors * SECTOR)
    put(img, 16, volume_descriptor(sectors))
    put(img, 17, boot_record())
    put(img, 18, b"\xFFCD001\x01")
    put(img, 19, cat)
    put(img, ROOT_LBA, dir_record(ROOT_LBA, SECTOR, 2, b"\x00") +
        dir_record(ROOT_LBA, SECTOR, 2, b"\x01") +
        dir_record(FILE_LBA, len(FILE_DATA), 0, b"HELLO.TXT;1") + more)
    put(img, BOOT_LBA, b"KAM-BOOT-IMG")
    put(img, FILE_LBA, FILE_DATA)
    put(img, PATH_L_LBA, path_table("<"))
    put(img, PATH_M_LBA, path_table(">"))
    return img


def read_file(path: str) -> bytes:
    with open(path, "rb") as f:
        return f.read()


def payload_problem(mbr: bytes, efiimg: bytes) -> Optional[str]:
    if len(mbr) != 512:
        return "mbr must be 512 bytes (1 BIOS sector)"
    if len(efiimg) % SECTOR or not 0 < len(efiimg) // SECTOR <= 65535:
        return "efiimg must be CD-sector aligned, 1 to 65535 sectors"
    return None


def build_bootable(a: argparse.Namespace) -> bytearray:
    """Add the BIOS payload at fixed LBAs and the EFI boot image."""
    stage2, mbr, efiimg = [read_file(p) for p in (a.stage2, a.mbr, a.efiimg)]
    problem = payload_problem(mbr, efiimg)
    if problem:
        raise ValueError(problem)
    efi_sectors = len(efiimg) // SECTOR
    efi_lba = STAGE2_LBA + -(-len(stage2) // SECTOR)
    img = build(efi_lba + efi_sectors, catalog(MBR_LBA, efi_sectors, efi_lba),
                dir_record(STAGE2_LBA, len(stage2), 0, b"KAM.BIN;1"))
    put(img, MBR_LBA, mbr)
    struct.pack_into("<Q", img, MBR_LBA * SECTOR + STAGE2_LBA_AT, STAGE2_LBA)
    put(img, STAGE2_LBA, stage2)
    put(img, efi_lba, efiimg)
    return img


def parse_args() -> argparse.Namespace:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--bootable", action="store_true",
                    help="El Torito bootable layout (BIOS + UEFI entries)")
    ap.add_argument("--stage2", default=None,
                    help="BIOS stage2 (mkstage2.py)")
    ap.add_argument("--mbr", default=None,
                    help="512B BIOS boot image (El Torito target)")
    ap.add_argument("--efiimg", default=None,
                    help="FAT image for the El Torito EFI section")
    a = ap.parse_args()
    if a.bootable and not all((a.stage2, a.mbr, a.efiimg)):
        ap.error("--bootable needs --stage2, --mbr and --efiimg")
    return a


def main() -> int:
    a = parse_args()
    try:
        img = (build_bootable(a) if a.bootable
               else build(PLAIN_SECTORS, catalog(BOOT_LBA)))
    except ValueError as e:
        print(f"mkiso: {e}", file=sys.stderr)
        return 1
    with open(a.out, "wb") as f:
        f.write(img)
    print(f"mkiso: {a.out} ({len(img)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

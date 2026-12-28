#!/usr/bin/env python3
"""imgcheck.py: structural audit for mkesp FAT images. Re-derives every
offset from the BPB/MBR instead of trusting the builder, and fails on:
bad signatures, FAT16-range violations, broken long names, unterminated,
short or shared cluster chains, missing expected files.
Usage: imgcheck.py IMG [--expect FATPATH ...]
"""
import argparse
import struct
import sys
from typing import Dict, List, Optional, Tuple

SECTOR = 512
ATTR_DIR = 0x10
ATTR_LFN = 0x0F


class CheckError(Exception):
    """The image breaks a rule of the format."""


def require(ok: bool, msg: str) -> None:
    if not ok:
        raise CheckError(msg)


def lfn_checksum(dos11: bytes) -> int:
    s = 0
    for b in dos11:
        s = ((s >> 1) + ((s & 1) << 7) + b) & 0xFF
    return s


def short_name(name11: bytes) -> str:
    stem = name11[:8].decode("ascii", "replace").rstrip()
    ext = name11[8:].decode("ascii", "replace").rstrip()
    return stem + ("." + ext if ext else "")


def long_name(recs: List[bytes], name11: bytes) -> str:
    """Decode long name records given in disk order (last part first)."""
    count = len(recs)
    order = [r[0] & 0x1F for r in recs]
    require(order == list(range(count, 0, -1)) and bool(recs[0][0] & 0x40),
            f"LFN chain broken before {name11!r}")
    require(all(r[13] == lfn_checksum(name11) for r in recs),
            f"LFN checksum wrong before {name11!r}")
    blob = b"".join(r[1:11] + r[14:26] + r[28:32] for r in reversed(recs))
    units = list(struct.unpack(f"<{len(blob) // 2}H", blob))
    end = units.index(0) if 0 in units else len(units)
    require(all(u == 0xFFFF for u in units[end + 1:]) and
            0xFFFF not in units[:end],
            f"LFN padding wrong before {name11!r}")
    return "".join(map(chr, units[:end]))


def find_volume(d: bytes) -> Tuple[int, int]:
    """(byte offset, sector count) of the first volume."""
    if d[510:512] != b"\x55\xAA" or d[446:446 + 48] == bytes(48):
        return 0, len(d) // SECTOR
    ptype = d[446 + 4]
    require(ptype in (0x0E, 0x06, 0x0C), f"partition type {ptype:#x}")
    start, total = struct.unpack_from("<II", d, 446 + 8)
    require((start + total) * SECTOR <= len(d), "partition exceeds image")
    return start * SECTOR, total


class Volume:
    def __init__(self, d: bytes) -> None:
        self.d = d
        self.base, total = find_volume(d)
        v = d[self.base:self.base + SECTOR]
        require(v[510:512] == b"\x55\xAA", "volume boot signature")
        bps = struct.unpack_from("<H", v, 11)[0]
        self.spc = v[13]
        reserved = struct.unpack_from("<H", v, 14)[0]
        fats = v[16]
        self.nroot = struct.unpack_from("<H", v, 17)[0]
        spf = struct.unpack_from("<H", v, 22)[0]
        require(bps == SECTOR and fats == 2 and self.nroot > 0 and spf > 0,
                f"BPB odd: bps={bps} fats={fats} roots={self.nroot} spf={spf}")
        root_sec = self.nroot * 32 // SECTOR
        self.first_data = reserved + fats * spf + root_sec
        self.root_off = self.base + (self.first_data - root_sec) * SECTOR
        self.ncl = (total - self.first_data) // self.spc
        require(4085 <= self.ncl <= 65525,
                f"cluster count {self.ncl} outside FAT16 range")
        require(v[54:62] == b"FAT16   ", f"unexpected type label {v[54:62]!r}")
        self.fat0 = self.base + reserved * SECTOR
        require(d[self.fat0:self.fat0 + 3] == b"\xF8\xFF\xFF",
                "FAT media descriptor")
        self.owner: Dict[int, str] = {}
        self.files: List[str] = []

    def cluster_off(self, cl: int) -> int:
        return self.base + (self.first_data + (cl - 2) * self.spc) * SECTOR

    def claim_chain(self, cl: int, what: str) -> int:
        """Walk a chain, claim its clusters, return its length in bytes."""
        count = 0
        while True:
            require(2 <= cl < self.ncl + 2, f"{what}: cluster {cl} out of range")
            require(cl not in self.owner,
                    f"{what}: cluster {cl} shared with {self.owner.get(cl)}")
            self.owner[cl] = what
            count += 1
            cl = struct.unpack_from("<H", self.d, self.fat0 + cl * 2)[0]
            if cl >= 0xFFF8:
                return count * self.spc * SECTOR

    def entry(self, e: bytes, name: str, path: str) -> None:
        cl = struct.unpack_from("<H", e, 26)[0]
        size = struct.unpack_from("<I", e, 28)[0]
        room = self.claim_chain(cl, path + name)
        if e[11] & ATTR_DIR:
            self.walk(self.cluster_off(cl), self.spc * SECTOR // 32,
                      path + name + "/")
            return
        require(size <= room, f"{path + name}: chain shorter than the file")
        self.files.append(path + name)

    def walk(self, off: int, slots: int, path: str) -> None:
        lfn: List[bytes] = []
        for o in range(off, off + slots * 32, 32):
            e = self.d[o:o + 32]
            if e[0] == 0x00:
                break
            if e[11] == ATTR_LFN and e[0] != 0xE5:
                lfn.append(e)
                continue
            if e[0] not in (0xE5, 0x2E):  # deleted, '.' and '..'
                name11 = e[0:11]
                name = long_name(lfn, name11) if lfn else short_name(name11)
                self.entry(e, name, path)
            lfn = []

    def check(self, expects: List[str]) -> None:
        self.walk(self.root_off, self.nroot, "")
        have = {f.upper() for f in self.files}
        for want in expects:
            require(want.upper() in have,
                    f"expected file missing: {want} (have {self.files[:8]})")


def audit(d: bytes, expects: List[str]) -> Optional[Volume]:
    try:
        vol = Volume(d)
        vol.check(expects)
    except CheckError as e:
        print(f"imgcheck FAIL: {e}")
        return None
    return vol


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("image")
    ap.add_argument("--expect", nargs="*", default=[])
    a = ap.parse_args()
    with open(a.image, "rb") as f:
        vol = audit(f.read(), a.expect)
    if vol is None:
        return 1
    print(f"imgcheck: OK ({len(vol.files)} files, {len(vol.owner)} "
          f"clusters, FAT16 x{vol.ncl})")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Host tests for the image tools. They drive the command lines and check
the bytes against the FAT specification, not against the other tool."""
import os
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from typing import List, Sequence

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SECTOR = 512


def tool(name: str, *args: str) -> 'subprocess.CompletedProcess[str]':
    return subprocess.run(
        [sys.executable, os.path.join(ROOT, 'tools', name), *args],
        capture_output=True, text=True, timeout=60, check=False)


class FatImageTest(unittest.TestCase):
    def setUp(self) -> None:
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        self.img = os.path.join(self.dir, 'out.img')
        self.src = self.source('src.bin', 5000)

    def source(self, name: str, size: int) -> str:
        path = os.path.join(self.dir, name)
        with open(path, 'wb') as f:
            f.write(b'K' * size)
        return path

    def build(self, *paths: str) -> bytes:
        args: List[str] = []
        for p in paths:
            args += ['--extra', f'{self.src}:{p}']
        r = tool('mkesp.py', '--out', self.img, '--sectors', '8192',
                 '--superfloppy', *args)
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(self.img, 'rb') as f:
            return f.read()

    @staticmethod
    def root_records(d: bytes) -> List[bytes]:
        reserved = struct.unpack_from('<H', d, 14)[0]
        spf = struct.unpack_from('<H', d, 22)[0]
        off = (reserved + d[16] * spf) * SECTOR
        recs = [d[o:o + 32] for o in range(off, off + 512 * 32, 32)]
        return [r for r in recs if r[0] != 0]

    def test_long_name_record_order(self) -> None:
        # FAT spec: the record right before the short entry is number 1 and
        # holds characters 1-13; the first record on disk holds the end of
        # the name, has the 0x40 flag, a NUL terminator and 0xFFFF padding.
        recs = self.root_records(self.build('VERYLONGNAME.TXT'))
        self.assertEqual([r[0] for r in recs[:2]], [0x42, 0x01])

        def chars(r: bytes) -> bytes:
            return r[1:11] + r[14:26] + r[28:32]
        self.assertEqual(chars(recs[1]), 'VERYLONGNAME.'.encode('utf-16-le'))
        self.assertEqual(chars(recs[0]),
                         'TXT\0'.encode('utf-16-le') + b'\xFF' * 18)

    def test_long_names_get_distinct_short_names(self) -> None:
        recs = self.root_records(self.build('LONGNAME-A.TXT', 'LONGNAME-B.TXT'))
        short = [r[0:11] for r in recs if r[11] != 0x0F]
        self.assertEqual(short, [b'LONGNA~1TXT', b'LONGNA~2TXT'])

    def test_subdirectory_has_dot_records(self) -> None:
        d = self.build('KAM/A.BIN')
        kam = self.root_records(d)[0]
        cluster = struct.unpack_from('<H', kam, 26)[0]
        off = d.index(b'.          \x10')
        self.assertEqual(struct.unpack_from('<H', d, off + 26)[0], cluster)
        self.assertEqual(d[off + 32:off + 44], b'..         \x10')
        self.assertEqual(struct.unpack_from('<H', d, off + 32 + 26)[0], 0)

    def test_file_larger_than_volume_is_refused(self) -> None:
        big = self.source('big.bin', 8 * 1024 * 1024)
        r = tool('mkesp.py', '--out', self.img, '--sectors', '8192',
                 '--extra', f'{big}:BIG.BIN')
        self.assertNotEqual(r.returncode, 0)
        self.assertFalse(os.path.exists(self.img))

    def test_imgcheck_accepts_long_names(self) -> None:
        self.build('KAM/VERYLONGNAME.TXT', 'KAM/A.BIN')
        r = tool('imgcheck.py', self.img, '--expect', 'KAM/VERYLONGNAME.TXT',
                 'KAM/A.BIN')
        self.assertEqual(r.returncode, 0, r.stdout)

    def test_imgcheck_reports_damage_in_subdirectories(self) -> None:
        d = bytearray(self.build('KAM/A.BIN'))
        rec = d.index(b'A       BIN')
        cluster = struct.unpack_from('<H', d, rec + 26)[0]
        reserved = struct.unpack_from('<H', d, 14)[0]
        struct.pack_into('<H', d, reserved * SECTOR + cluster * 2, 0)
        with open(self.img, 'wb') as f:
            f.write(d)
        r = tool('imgcheck.py', self.img)
        self.assertEqual(r.returncode, 1, r.stdout)
        self.assertIn('KAM/A.BIN', r.stdout)


class IsoImageTest(unittest.TestCase):
    def test_directory_record_layout(self) -> None:
        # ECMA-119 9.1: volume sequence number at offset 28, name length at
        # 32, name at 33. 8.4.12: the PVD gives the logical block size.
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, 'out.iso')
            r = tool('mkiso.py', '--out', path)
            self.assertEqual(r.returncode, 0, r.stderr)
            with open(path, 'rb') as f:
                d = f.read()
            listing = tool('isoinfo.py', path)
        self.assertEqual(d[16 * 2048 + 128:16 * 2048 + 132], b'\x00\x08\x08\x00')
        root = 20 * 2048
        self.assertEqual((d[root], d[root + 32], d[root + 33]), (34, 1, 0))
        rec = d[root + 68:root + 68 + 44]
        self.assertEqual(rec[0], 44)
        self.assertEqual(rec[28:32], b'\x01\x00\x00\x01')
        self.assertEqual(rec[32:44], b'\x0bHELLO.TXT;1')
        self.assertIn('HELLO.TXT lba=22 size=14', listing.stdout)


class UsbImageTest(unittest.TestCase):
    def setUp(self) -> None:
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        self.src = self.path('src.bin', b'K' * 5000)

    def path(self, name: str, data: bytes = b'') -> str:
        path = os.path.join(self.dir, name)
        if data:
            with open(path, 'wb') as f:
                f.write(data)
        return path

    def mkusb(self, *esp_args: str, options: Sequence[str] = ()
              ) -> 'subprocess.CompletedProcess[str]':
        esp = self.path('esp.img')
        r = tool('mkesp.py', '--out', esp, '--sectors', '8192', '--extra',
                 f'{self.src}:A.BIN', *esp_args)
        self.assertEqual(r.returncode, 0, r.stderr)
        mbr = self.path('mbr.bin', b'\x90' * 100 + bytes(410) + b'\x55\xAA')
        return tool('mkusb.py', '--mbr', mbr, '--stage2', self.src,
                    '--esp', esp, '--out', self.path('usb.img'), *options)

    def test_partition_holds_the_volume_itself(self) -> None:
        # The partition entry must point at a FAT boot sector, and its
        # hidden sector count (FAT spec, offset 28) is the partition start.
        r = self.mkusb('--superfloppy')
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(self.path('usb.img'), 'rb') as f:
            d = f.read()
        start = struct.unpack_from('<I', d, 446 + 8)[0]
        boot = d[start * SECTOR:(start + 1) * SECTOR]
        self.assertEqual(boot[54:59], b'FAT16')
        self.assertEqual(struct.unpack_from('<I', boot, 28)[0], start)

    def test_gpt_tables(self) -> None:
        # UEFI specification 5.3: both headers and the table carry a CRC-32,
        # a header counts its own checksum as zero, and each header names
        # the other. 21686148-... is the type of a BIOS boot partition.
        r = self.mkusb('--superfloppy', options=['--gpt'])
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(self.path('usb.img'), 'rb') as f:
            d = f.read()
        last = len(d) // SECTOR - 1
        self.assertEqual(d[450], 0xEE)
        for own, other in ((1, last), (last, 1)):
            head = d[own * SECTOR:own * SECTOR + 92]
            crc = struct.unpack_from('<I', head, 16)[0]
            self.assertEqual(
                crc, zlib.crc32(head[:16] + bytes(4) + head[20:]))
            self.assertEqual(struct.unpack_from('<QQ', head, 24),
                             (own, other))
            table, n, size, crc = struct.unpack_from('<QIII', head, 72)
            entries = d[table * SECTOR:table * SECTOR + n * size]
            self.assertEqual(crc, zlib.crc32(entries))
            self.assertEqual(entries[:16], b'Hah!IdontNeedEFI')
            start = struct.unpack_from('<Q', entries, 32)[0]
            self.assertEqual(struct.unpack_from('<Q', d, 432)[0], start)
            self.assertEqual(d[start * SECTOR:start * SECTOR + 5000],
                             b'K' * 5000)

    def test_stage2_must_fit_before_the_partition(self) -> None:
        self.src = self.path('src.bin', b'K' * (2047 * SECTOR + 1))
        r = self.mkusb('--superfloppy')
        self.assertNotEqual(r.returncode, 0)
        self.assertFalse(os.path.exists(self.path('usb.img')))

    def test_disk_image_is_refused(self) -> None:
        # A disk inside a partition: only some firmware looks two deep.
        r = self.mkusb()
        self.assertNotEqual(r.returncode, 0)
        self.assertFalse(os.path.exists(self.path('usb.img')))


class BootTextTest(unittest.TestCase):
    """The texts that mkusb.py puts at the end of the first 2KB of stage2:
    16 bytes for the keyboard, then 64 for the volume (bios_addrs.h)."""

    def build(self, *options: str) -> 'subprocess.CompletedProcess[str]':
        with tempfile.TemporaryDirectory() as tmp:
            paths = {}
            for name, data in (('mbr', bytes(510) + b'\x55\xaa'),
                               ('stage2', b'\xee' * 4096)):
                paths[name] = os.path.join(tmp, name)
                with open(paths[name], 'wb') as f:
                    f.write(data)
            esp, out = os.path.join(tmp, 'esp'), os.path.join(tmp, 'out')
            r = tool('mkesp.py', '--out', esp, '--superfloppy',
                     '--sectors', '8192', '--extra',
                     f'{paths["mbr"]}:A.BIN')
            self.assertEqual(r.returncode, 0, r.stderr)
            r = tool('mkusb.py', '--mbr', paths['mbr'], '--stage2',
                     paths['stage2'], '--esp', esp, '--out', out, *options)
            if r.returncode == 0:
                with open(out, 'rb') as f:
                    self.stage2 = f.read()[SECTOR:SECTOR + 4096]
            return r

    def test_keyboard(self) -> None:
        self.assertEqual(self.build('--keyboard', 'trq').returncode, 0)
        self.assertEqual(self.stage2, b'\xee' * 1968 + b'trq'.ljust(16, b'\0') +
                         b'\xee' * 2112)
        self.assertEqual(self.build('--keyboard', 'de-nodeadkeys',
                                    '--config-volume', 'x').returncode, 0)
        self.assertEqual(self.stage2[1968:2048],
                         b'de-nodeadkeys\0\0\0' + b'x'.ljust(64, b'\0'))

    def test_too_long(self) -> None:
        self.assertNotEqual(self.build('--keyboard', 'k' * 16).returncode, 0)


class PasswordTest(unittest.TestCase):
    """The boot prompt takes ASCII 32-126, at most 63 characters. A password
    or salt outside that would lock its owner out."""

    def refused(self, *args: str) -> None:
        r = tool('mkpasswd.py', *args)
        self.assertNotEqual(r.returncode, 0, args)
        self.assertEqual(r.stdout, '', args)

    def test_unusable_values_are_refused(self) -> None:
        for bad in ('', '\u015fifre', 'a' * 64, 'tab\there', 'line\nend'):
            self.refused('--password', bad, '--salt', 'S')
            self.refused('--password', 'kamboot', '--salt', bad)
        self.refused('--password', 'kamboot', '--salt', ' S')

    def test_longest_password_is_accepted(self) -> None:
        r = tool('mkpasswd.py', '--password', '~' * 63, '--salt', 'b' * 63)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_password_from_stdin(self) -> None:
        # SHA-256("abc") from FIPS 180-2: salt "a", password "bc".
        r = subprocess.run(
            [sys.executable, os.path.join(ROOT, 'tools', 'mkpasswd.py'),
             '--salt', 'a'],
            input='bc\n', capture_output=True, text=True, timeout=60,
            check=False)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn('password_hash ba7816bf8f01cfea414140de5dae2223'
                      'b00361a396177a9cb410ff61f20015ad\n', r.stdout)


if __name__ == '__main__':
    unittest.main()

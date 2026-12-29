#!/usr/bin/env python3
"""The changes to the setup disc of Windows (src/core/winiso.c), checked with
wimlib, a program that has nothing in common with KAM.
Usage: test_winiso.py WINCHECK ATTACH.EXE
"""
import hashlib
import lzma
import os
import random
import struct
import subprocess
import sys
import tempfile
import unittest
from typing import Dict, List, Tuple

import fixture_tree

HERE = os.path.dirname(os.path.abspath(__file__))
WINCHECK = PROGRAM = ''
FUZZ_RUNS = 3000

# [LaunchApps] starts its programs one after the other and waits for each.
SHELL = (b'[LaunchApps]\r\n%SYSTEMROOT%\\System32\\wpeinit.exe\r\n'
         b'%SYSTEMDRIVE%\\kam.exe\r\n%SYSTEMDRIVE%\\setup.exe\r\n')


def run(*args: str) -> 'subprocess.CompletedProcess[str]':
    return subprocess.run(args, capture_output=True, text=True, check=False,
                          timeout=600)


def tree(root: str) -> Dict[str, bytes]:
    files = {}
    for path, _, names in os.walk(root):
        for name in names:
            full = os.path.join(path, name)
            with open(full, 'rb') as f:
                files[os.path.relpath(full, root)] = f.read()
    return files


class WinIsoTest(unittest.TestCase):
    tmp: 'tempfile.TemporaryDirectory[str]'
    root: str
    disc: str

    @classmethod
    def setUpClass(cls) -> None:
        cls.tmp = tempfile.TemporaryDirectory()
        cls.root = cls.tmp.name
        fixture_tree.make_windows(cls.root)
        cls.disc = os.path.join(cls.root, 'windows.iso')
        with lzma.open(os.path.join(HERE, 'images/iso-windows.img.xz')
                       ) as src, open(cls.disc, 'wb') as dst:
            dst.write(src.read())

    @classmethod
    def tearDownClass(cls) -> None:
        cls.tmp.cleanup()

    def ok(self, *args: str) -> str:
        r = run(*args)
        self.assertEqual(r.returncode, 0,
                         r.stdout[-1500:] + r.stderr[-3000:])
        return r.stdout

    def change(self, path: str) -> Tuple[str, bytes]:
        out = os.path.join(self.root, 'new.wim')
        self.ok(WINCHECK, self.disc, PROGRAM, path, out)
        with open(out + '.iso', 'rb') as f:
            return out, f.read()

    def unpack(self, wim: str, image: int) -> Dict[str, bytes]:
        with tempfile.TemporaryDirectory(dir=self.root) as to:
            self.ok('wimlib-imagex', 'apply', wim, str(image), to)
            return tree(to)

    def test_files(self) -> None:
        wim, _ = self.change('\\iso\\Windows 11 \u015feker.iso')
        self.ok('wimlib-imagex', 'verify', wim)
        want = tree(os.path.join(self.root, 'setup'))
        got = self.unpack(wim, 2)
        program = got.pop('kam.exe')
        self.assertEqual(got.pop('Windows/System32/winpeshl.ini'), SHELL)
        self.assertEqual(got, want)
        self.assertEqual(self.unpack(wim, 1),
                         tree(os.path.join(self.root, 'pe')))
        # The program is the one of the loader, and knows its ISO.
        with open(PROGRAM, 'rb') as f:
            old = f.read()
        at = old.index(b'KAM-ISO-TARGET-1')
        path = '\\iso\\Windows 11 \u015feker.iso'.encode('utf-16le')
        self.assertEqual(
            program, old[:at + 16] +
            struct.pack('<Q', os.path.getsize(self.disc)) + path +
            old[at + 24 + len(path):])

    def test_names_stay_in_order(self) -> None:
        """Windows may search the list of a directory for a name."""
        wim, _ = self.change('\\a.iso')
        listing = self.ok('wimlib-imagex', 'dir', wim, '2', '--detailed')
        self.assertIn('kam.exe', listing)
        with open(wim, 'rb') as f:
            data = f.read()
        at, size = struct.unpack_from('<QQ', data, 96 + 8)
        meta = data[at:at + size]
        root = max(8, (struct.unpack_from('<I', meta)[0] + 7) & ~7)
        names = self.children(meta, root)
        self.assertEqual(names, sorted(names, key=str.upper))
        self.assertEqual(names, ['kam.exe', 'setup.exe', 'Users', 'Windows'])

    @staticmethod
    def children(meta: bytes, at: int) -> List[str]:
        names = []
        at = struct.unpack_from('<Q', meta, at + 16)[0]
        while struct.unpack_from('<Q', meta, at)[0]:
            n = struct.unpack_from('<H', meta, at + 100)[0]
            names.append(meta[at + 102:at + 102 + n].decode('utf-16le'))
            at += (struct.unpack_from('<Q', meta, at)[0] + 7) & ~7
        return names

    def test_disc(self) -> None:
        """Only the end of boot.wim lies in a file that is not needed, and the
        firmware finds the loader without the question."""
        _, new = self.change('\\a.iso')
        with open(self.disc, 'rb') as f:
            old = f.read()
        self.assertEqual(len(new), len(old))
        changed = [i for i in range(0, len(old), 2048)
                   if old[i:i + 2048] != new[i:i + 2048]]
        install = [i for i in changed
                   if old[i:].startswith(b'KAM-MARK install.wim')]
        # The boot catalog, the header of boot.wim, its entry in UDF.
        self.assertEqual(len(changed) - len(install), 3)
        catalog = struct.unpack_from('<I', new, 17 * 2048 + 71)[0] * 2048
        loader = struct.unpack_from('<I', new, catalog + 96 + 8)[0] * 2048
        self.assertTrue(new[loader:].startswith(
            b'KAM-MARK efisys_noprompt.bin 0 '))

    def test_refused(self) -> None:
        """A disc with its own start program, and a path that does not fit."""
        out, _ = self.change('\\a.iso')
        twice = os.path.join(self.root, 'twice.wim')
        r = run(WINCHECK, out + '.iso', PROGRAM, '\\a.iso', twice)
        self.assertEqual(r.returncode, 1, r.stderr[-2000:])
        self.assertIn('starts Windows in its own way', r.stdout)
        # 511 characters are the most that wincheck itself takes.
        r = run(WINCHECK, self.disc, PROGRAM, '\\' + 'a' * 511, twice)
        self.assertNotEqual(r.returncode, 0)
        self.assertFalse(os.path.exists(twice))

    def test_damaged(self) -> None:
        out = self.ok(WINCHECK, self.disc, PROGRAM, 'fuzz', '1',
                      str(FUZZ_RUNS))
        self.assertNotIn(' 0 without', out)


class LzxTest(unittest.TestCase):
    """Data of many kinds that wimlib packed."""

    @staticmethod
    def samples() -> List[bytes]:
        rnd = random.Random(13)
        words = [rnd.randbytes(rnd.randrange(2, 9)) for _ in range(500)]
        text = b''.join(rnd.choice(words) for _ in range(40000))
        calls = b''.join(rnd.choice(words[:40]) + b'\xe8' +
                         rnd.randrange(-40000, 13000000).to_bytes(
                             4, 'little', signed=True)
                         for _ in range(20000))
        mixed = b''.join(rnd.randbytes(9000) + text[i * 700:i * 700 + 9000]
                         for i in range(30))
        return [text, calls, mixed, b'a' * 100000, text[:32768], text[:32769],
                text[:7] * 3, bytes(range(256)) * 300,
                rnd.randbytes(40000) + b'b' * 40000]

    def test_unpack(self) -> None:
        for level in ('20', '50', '100'):
            with tempfile.TemporaryDirectory() as root:
                self.check(root, level)

    def check(self, root: str, level: str) -> None:
        want = {}
        for i, data in enumerate(self.samples()):
            fixture_tree.write(root, f'in/{i}', data)
            want[hashlib.sha1(data).digest()] = data
        wim = os.path.join(root, 'x.wim')
        r = run('wimlib-imagex', 'capture', os.path.join(root, 'in'), wim,
                '--compress=LZX:' + level)
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(wim, 'rb') as f:
            head = f.read()
        at, size = struct.unpack_from('<QQ', head, 48 + 8)
        seen = 0
        for i in range(at, at + size, 50):
            raw, where, full = struct.unpack_from('<QQQ', head, i)
            data = want.get(head[i + 30:i + 50])
            if data is None or not raw >> 56 & 4:
                continue
            r = run(WINCHECK, wim, 'unpack', str(where),
                    str(raw & (1 << 56) - 1), str(full))
            self.assertEqual(r.stdout.strip(),
                             hashlib.sha256(data).hexdigest(), r.stderr[-900:])
            seen += 1
        self.assertGreaterEqual(seen, 8)


if __name__ == '__main__':
    WINCHECK, PROGRAM = sys.argv[1:3]
    unittest.main(argv=sys.argv[:1])

#!/usr/bin/env python3
"""Checks the file system readers against images of the real tools.

A directory with known files goes into an image. fscheck (tests/fscheck.c)
lists that image with the code of the loader, and every name, size, content
and link has to match the directory. Then the image is damaged at random.
Usage: test_fs.py FSCHECK MKE2FS
"""
import hashlib
import json
import lzma
import os
import re
import random
import struct
import subprocess
import sys
import tempfile
import unittest
from typing import Any, Callable, Dict, List

import fixture_tree

FSCHECK = MKE2FS = ''
FUZZ_RUNS = 3000
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def run(*args: str) -> None:
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL)


def sha(path: str) -> str:
    with open(path, 'rb') as f:
        return hashlib.sha256(f.read()).hexdigest()


def write(root: str, name: str, data: bytes) -> None:
    path = os.path.join(root, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(data)


def write_holes(root: str, name: str, parts: Dict[int, bytes],
                size: int) -> None:
    """A sparse file: only the parts are data."""
    path = os.path.join(root, name)
    with open(path, 'wb') as f:
        for at, data in parts.items():
            f.seek(at)
            f.write(data)
        f.truncate(size)


def make_tree(root: str) -> None:
    rnd = random.Random(7)
    write(root, 'boot/vmlinuz-6.12.1', rnd.randbytes(300001))
    write(root, 'boot/initrd.img-6.12.1', rnd.randbytes(5 << 20))
    write(root, 'boot/empty', b'')
    write(root, 'boot/one', b'x')
    write(root, 'boot/block', rnd.randbytes(4096))
    write(root, 'boot/\u015feker \u20ac.conf', b'title \xc3\xbc\n')
    for i in range(1500):  # more than one block, indexed on ext4
        write(root, f'many/a-rather-long-file-name-number-{i:05}.conf', b'')
    # Every second block: more extents than one node holds. The last part
    # needs the third level of a classic block map with 1KB blocks.
    parts = {i * 8192: rnd.randbytes(4096) for i in range(1200)}
    parts[70 << 20] = b'the end'
    write_holes(root, 'boot/holes', parts, (70 << 20) + 5000)
    os.symlink('boot/vmlinuz-6.12.1', os.path.join(root, 'vmlinuz'))
    os.symlink('/boot/' + './' * 60 + 'one', os.path.join(root, 'long'))
    os.symlink('../boot/../vmlinuz', os.path.join(root, 'boot/twice'))
    os.symlink('circle', os.path.join(root, 'circle'))
    os.symlink('missing', os.path.join(root, 'dead'))
    os.symlink('boot', os.path.join(root, 'dir'))


def expected(root: str) -> List[str]:
    lines = []
    for base, dirs, files in os.walk(root):
        for name in dirs + files:
            path = os.path.join(base, name)
            rel = '/' + os.path.relpath(path, root)
            if os.path.islink(path):
                lines.append(f'L {rel} {os.readlink(path)}')
            elif os.path.isdir(path):
                lines.append(f'D {rel}')
            else:
                lines.append(f'F {rel} {os.path.getsize(path)} {sha(path)} 0')
    return sorted(lines)


def fscheck(*args: str) -> 'subprocess.CompletedProcess[str]':
    return subprocess.run([FSCHECK, *args], capture_output=True, text=True,
                          encoding='utf-8', timeout=300, check=False)


class ExtTest(unittest.TestCase):
    tmp: 'tempfile.TemporaryDirectory[str]'
    tree: str

    @classmethod
    def setUpClass(cls) -> None:
        cls.tmp = tempfile.TemporaryDirectory()
        cls.tree = os.path.join(cls.tmp.name, 'tree')
        os.mkdir(cls.tree)
        make_tree(cls.tree)

    @classmethod
    def tearDownClass(cls) -> None:
        cls.tmp.cleanup()

    def image(self, name: str, tree: str, *options: str,
              size: str = '64M') -> str:
        path = os.path.join(self.tmp.name, name)
        r = subprocess.run(
            [MKE2FS, '-q', '-F', '-L', 'my label', '-U',
             '15c26993-ac30-424a-9c4b-faec4434d234', '-d', tree, *options,
             path, size],
            capture_output=True, text=True, check=False)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.addCleanup(os.remove, path)
        return path

    def check(self, name: str, *options: str) -> str:
        img = self.image(name, self.tree, *options)
        r = fscheck(img)
        self.assertEqual(r.returncode, 0, r.stdout[-500:] + r.stderr[-2000:])
        lines = r.stdout.splitlines()
        self.assertEqual(lines[0], 'mount ext uuid=15c26993-ac30-424a-9c4b-'
                         'faec4434d234 label=my label')
        found = sorted(x for x in lines[1:] if '/lost+found' not in x)
        self.assertEqual(found, expected(self.tree))
        return img

    def test_ext4(self) -> None:
        self.check('ext4', '-t', 'ext4')

    def test_ext4_small_blocks(self) -> None:
        self.check('ext4-1k', '-t', 'ext4', '-b', '1024')

    def test_ext4_large_blocks(self) -> None:
        self.check('ext4-64k', '-t', 'ext4', '-b', '65536', '-N', '4096')

    def test_ext4_meta_bg(self) -> None:
        self.check('ext4-meta', '-t', 'ext4', '-b', '1024', '-O',
                   'meta_bg,^resize_inode')

    def test_ext4_32bit(self) -> None:
        self.check('ext4-32', '-t', 'ext4', '-O', '^64bit,^metadata_csum')

    def test_ext4_sparse_super2(self) -> None:
        self.check('ext4-s2', '-t', 'ext4', '-b', '1024', '-O',
                   'sparse_super2,meta_bg,^resize_inode')

    def test_ext3(self) -> None:
        self.check('ext3', '-t', 'ext3')

    def test_ext2_small_blocks(self) -> None:
        self.check('ext2', '-t', 'ext2', '-b', '1024')

    def test_ext2_revision_0(self) -> None:
        """mke2fs cannot make these any more. Without features and with
        128-byte inodes, the revision number is the only difference."""
        img = self.check('ext2-r0', '-t', 'ext2', '-O', 'none', '-I', '128')
        before = fscheck(img).stdout
        with open(img, 'r+b') as f:
            f.seek(1024 + 0x5C)
            self.assertEqual(f.read(12), bytes(12))  # no feature at all
            f.seek(1024 + 0x4C)
            f.write(bytes(4))
            f.seek(1024 + 0x58)
            f.write(bytes(2))  # revision 0 has no inode size field
        self.assertEqual(fscheck(img).stdout, before)

    def test_paths(self) -> None:
        img = self.image('paths', self.tree, '-t', 'ext4')
        kernel = sha(os.path.join(self.tree, 'boot/vmlinuz-6.12.1'))
        one = hashlib.sha256(b'x').hexdigest()
        for path, want in (
                ('/vmlinuz', f'F /vmlinuz 300001 {kernel} 0'),
                ('\\boot\\twice', f'F \\boot\\twice 300001 {kernel} 0'),
                ('/dir/../dir/one', f'F /dir/../dir/one 1 {one} 0'),
                ('/../../boot/one', f'F /../../boot/one 1 {one} 0'),
                ('/long', f'F /long 1 {one} 0'),
                ('/BOOT/one', 'status 1'),
                ('/boot/on', 'status 1'),
                ('/boot/one/more', 'status 1'),
                ('/dead', 'status 1'),
                ('/circle', 'status 2')):
            r = fscheck(img, 'find', path)
            self.assertEqual(r.stdout.splitlines()[1:], [want], path)

    def debugfs(self, img: str, *commands: str) -> str:
        """The answers of debugfs, which exits with 0 on an error too."""
        args = [x for c in commands for x in ('-R', c)]
        r = subprocess.run([os.path.join(os.path.dirname(MKE2FS),
                                         'debugfs'), '-w', *args, img],
                           capture_output=True, text=True, check=False)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(len(r.stderr.splitlines()), 1, r.stderr)
        return r.stdout

    def where(self, img: str, path: str) -> str:
        r = fscheck(img, 'where', path)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr[-2000:])
        return r.stdout.splitlines()[1]

    def small_tree(self) -> str:
        tree = os.path.join(self.tmp.name, 'where')
        if not os.path.isdir(tree):
            write(tree, 'before', b'x' * 5000)
            write(tree, 'STATE', b'KAMSTATE' + bytes(504))
            write(tree, 'short', b'KAMSTATE')
            write_holes(tree, 'hole', {8192: b'z' * 4096}, 12288)
        return tree

    def test_write_place(self) -> None:
        """debugfs names the block of the file."""
        for kind, size in (('ext4', 1024), ('ext4', 4096), ('ext2', 1024)):
            img = self.image(f'where-{kind}-{size}', self.small_tree(), '-t',
                             kind, '-b', str(size))
            block = int(self.debugfs(img, 'bmap /STATE 0'))
            self.assertEqual(self.where(img, '/STATE'),
                             f'sector {block * size // 512}')

    def test_write_refused(self) -> None:
        """Places where a write of 512 bytes would lose data, or would need
        a change of the file system. 2 = broken, 3 = unsupported."""
        img = self.image('nowhere', self.small_tree(), '-t', 'ext4')
        self.assertEqual(self.where(img, '/none'), 'status 1')
        self.assertEqual(self.where(img, '/'), 'status 2')
        self.assertEqual(self.where(img, '/short'), 'status 2')
        self.assertEqual(self.where(img, '/hole'), 'status 3')
        # Extents, and the flag for data in the journal.
        self.debugfs(img, 'set_inode_field /STATE flags 0x84000')
        self.assertEqual(self.where(img, '/STATE'), 'status 3')
        self.debugfs(img, 'set_inode_field /STATE flags 0x80010')
        self.assertEqual(self.where(img, '/STATE'), 'status 3')
        self.debugfs(img, 'set_inode_field /STATE flags 0x80000')
        self.assertTrue(self.where(img, '/STATE').startswith('sector '))
        # A crash: the journal may hold a newer copy of the block.
        self.debugfs(img, 'feature needs_recovery')
        self.assertEqual(self.where(img, '/STATE'), 'status 3')

    def test_write_inline(self) -> None:
        """The data is in the inode, next to other fields."""
        img = self.image('inline', self.small_tree(), '-t', 'ext4', '-I',
                         '1024', '-O', 'inline_data')
        self.assertIn('0x10000000', self.debugfs(img, 'stat /STATE'))
        self.assertEqual(self.where(img, '/STATE'), 'status 3')

    def test_write_unwritten(self) -> None:
        """fallocate gives blocks that still read as zeros."""
        img = self.image('unwritten', self.small_tree(), '-t', 'ext4')
        self.assertEqual(self.debugfs(img, 'bmap /hole 0').strip(), '0')
        self.debugfs(img, 'fallocate /hole 0 0')
        self.assertNotEqual(self.debugfs(img, 'bmap /hole 0').strip(), '0')
        self.assertEqual(self.where(img, '/hole'), 'status 3')

    def test_refused(self) -> None:
        """A feature that KAM does not know stops the mount."""
        img = self.image('refused', self.tree, '-t', 'ext4')
        with open(img, 'r+b') as f:
            f.seek(1024 + 0x62)
            f.write(b'\x10')  # an incompat bit nobody has defined
        self.assertEqual(fscheck(img).stdout, 'mount 3\n')

    def test_damaged(self) -> None:
        small = os.path.join(self.tmp.name, 'small')
        make_small(small)
        for i, options in enumerate((
                ('-t', 'ext4', '-b', '1024'), ('-t', 'ext4'),
                ('-t', 'ext2', '-b', '1024'))):
            self.fuzz(self.image(f'fuzz{i}', small, *options, '-N', '64',
                                 size='2M'))
        fat = os.path.join(self.tmp.name, 'fat')
        run(sys.executable, os.path.join(ROOT, 'tools/mkesp.py'), '--out',
            fat, '--superfloppy', '--sectors', '8192', '--extra',
            f'{small}/vmlinuz:KAM/a-kernel-with-a-long-name', '--extra',
            f'{small}/loader/entries/a.conf:LOADER/ENTRIES/A.CON')
        self.fuzz(fat)

    def fuzz(self, img: str) -> None:
        r = fscheck(img, 'fuzz', '1', str(FUZZ_RUNS))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr[-3000:])
        self.assertNotIn(' 0 mounted', r.stdout)

    def test_indexed_directory(self) -> None:
        """mke2fs writes plain directories, Linux indexes the long ones."""
        img = self.image('htree', self.tree, '-t', 'ext4')
        before = fscheck(img).stdout.splitlines()
        # 1 = errors fixed: with -D it always changes the directories.
        r = subprocess.run([os.path.join(os.path.dirname(MKE2FS), 'e2fsck'),
                            '-fyD', img], capture_output=True, text=True,
                           check=False)
        self.assertLessEqual(r.returncode, 1, r.stdout + r.stderr)
        with open(img, 'rb') as f:
            f.seek(1024 + 0x5C)
            self.assertTrue(f.read(1)[0] & 0x20)  # dir_index
        after = fscheck(img).stdout.splitlines()
        self.assertEqual(sorted(after), sorted(before))
        self.assertNotEqual(after, before, 'the order did not change')


def make_small(root: str) -> None:
    rnd = random.Random(8)
    write(root, 'loader/entries/a.conf', b'title A\nlinux /vmlinuz\n')
    write(root, 'vmlinuz', rnd.randbytes(40000))
    write_holes(root, 'holes', {i * 8192: b'z' * 4096 for i in range(30)},
                300000)
    for i in range(20):
        write(root, f'many/file-{i}', b'')
    os.symlink('vmlinuz', os.path.join(root, 'link'))


class FixtureTest(unittest.TestCase):
    """Images that Linux wrote (tests/mkfixtures.py)."""
    tmp: 'tempfile.TemporaryDirectory[str]'
    trees: Dict[str, str]

    @classmethod
    def setUpClass(cls) -> None:
        cls.tmp = tempfile.TemporaryDirectory()
        cls.trees = {}
        for name, make in fixture_tree.TREES.items():
            cls.trees[name] = os.path.join(cls.tmp.name, name)
            os.mkdir(cls.trees[name])
            make(cls.trees[name])

    @classmethod
    def tearDownClass(cls) -> None:
        cls.tmp.cleanup()

    def image(self, name: str) -> str:
        fd, path = tempfile.mkstemp('.img', name, self.tmp.name)
        with lzma.open(os.path.join(ROOT, 'tests/images', name + '.img.xz')
                       ) as src, open(fd, 'wb') as dst:
            dst.write(src.read())
        self.addCleanup(os.remove, path)
        return path

    def check(self, name: str, tree: str, first: str) -> str:
        img = self.image(name)
        r = fscheck(img)
        self.assertEqual(r.returncode, 0, r.stdout[-500:] + r.stderr[-2000:])
        lines = r.stdout.splitlines()
        self.assertEqual(lines[0], 'mount ' + first)
        self.assertEqual(sorted(lines[1:]), expected(self.trees[tree]))
        return img

    def fuzz(self, img: str, runs: int = FUZZ_RUNS) -> None:
        r = fscheck(img, 'fuzz', '1', str(runs))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr[-3000:])
        self.assertNotIn(' 0 mounted', r.stdout)

    def holds(self, img: str, *magics: bytes) -> None:
        """The image has the structures that the test is about."""
        with open(img, 'rb') as f:
            data = f.read()
        starts = {data[i:i + 4] for i in range(0, len(data), 512)}
        for magic in magics:
            self.assertIn(magic, starts)


class XfsTest(FixtureTest):
    FIRST = 'xfs uuid=5c26993a-ac30-424a-9c4b-faec4434d234 label=my label'

    def test_v5(self) -> None:
        img = self.check('xfs-v5', 'full', self.FIRST)
        # Extent tree, directory of one block and of many, long link.
        self.holds(img, b'BMA3', b'XDB3', b'XDD3', b'XSLM')

    def test_v5_small_blocks(self) -> None:
        self.check('xfs-1k', 'full', self.FIRST)

    def test_v5_large_directory_blocks(self) -> None:
        self.check('xfs-dir64k', 'full', self.FIRST)

    def test_v4(self) -> None:
        img = self.check('xfs-v4', 'full', self.FIRST)
        self.holds(img, b'BMAP', b'XD2B', b'XD2D')

    def test_v4_small_blocks(self) -> None:
        self.check('xfs-v4-512', 'full', self.FIRST)

    def test_paths(self) -> None:
        img = self.image('xfs-v5')
        one = hashlib.sha256(b'x').hexdigest()
        for path, want in (
                ('/dir/../longer', f'F /dir/../longer 1 {one} 0'),
                ('/BOOT/one', 'status 1'), ('/circle', 'status 2')):
            r = fscheck(img, 'find', path)
            self.assertEqual(r.stdout.splitlines()[1:], [want], path)

    def test_no_write(self) -> None:
        """The journal may hold a newer copy of any block."""
        r = fscheck(self.image('xfs-v5'), 'where', '/boot/vmlinuz-6.12.1')
        self.assertEqual(r.stdout.splitlines()[1:], ['status 3'])

    def test_refused(self) -> None:
        """needs repair, and a feature that nobody has defined."""
        img = self.image('xfs-small')
        for bit in (0x10, 0x80000000):
            with open(img, 'r+b') as f:
                f.seek(216)
                f.write(bit.to_bytes(4, 'big'))
            self.assertEqual(fscheck(img).stdout, 'mount 3\n')

    def test_large_inode_numbers(self) -> None:
        """Volumes above 1TB have inode numbers of 8 bytes in the short
        directories. The numbers here are small, written in the long form."""
        img = self.check('xfs-small4', 'small', self.FIRST)
        before = fscheck(img).stdout
        with open(img, 'r+b') as f:
            data = f.read()
            # The journal has a copy of the entry too, but not behind an inode.
            # Before the name: count, count of long numbers, parent, length,
            # tag.
            names = [m.start() for m in re.finditer(b'a[.]conf', data)
                     if data[m.start() - 109:m.start() - 107] == b'IN']
            self.assertEqual(len(names), 1)
            name = names[0]
            at = name - 9
            self.assertEqual(data[at:at + 2], b'\x01\x00')
            new = (b'\x01\x01' + bytes(4) + data[at + 2:at + 6] +
                   data[at + 6:name + 7] + bytes(4) + data[name + 7:name + 11])
            f.seek(at)
            f.write(new)
            f.seek(at - 100 + 56)
            f.write(len(new).to_bytes(8, 'big'))
        self.assertEqual(fscheck(img).stdout, before)

    def test_damaged(self) -> None:
        self.fuzz(self.check('xfs-small', 'small', self.FIRST))
        self.fuzz(self.check('xfs-small4', 'small', self.FIRST))


def crc32c(data: bytes) -> int:
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = crc >> 1 ^ (0x82F63B78 if crc & 1 else 0)
    return crc ^ 0xFFFFFFFF


class BtrfsTest(FixtureTest):
    ID = '-ac30-424a-9c4b-faec4434d234'
    FIRST = f'btrfs uuid=5c26993a{ID} label=my label'
    SUPER = 0x10000

    def test_plain(self) -> None:
        self.check('btrfs', 'full', self.FIRST)

    def test_hole_items(self) -> None:
        self.check('btrfs-holes', 'full', self.FIRST)

    def test_mixed_groups(self) -> None:
        self.check('btrfs-mixed', 'small', self.FIRST)

    def packs(self, img: str, kind: int) -> 'set[int]':
        """Which kinds of extents pack their data this way: 0 = in the item,
        1 = with a place of their own. Every leaf of the image counts."""
        with open(img, 'rb') as f:
            data = f.read()
        size = struct.unpack_from('<I', data, self.SUPER + 148)[0]
        fsid = data[self.SUPER + 32:self.SUPER + 48]
        found = set()
        for at in range(0, len(data) - size, 4096):
            if data[at + 32:at + 48] != fsid or data[at + 100]:
                continue
            for i in range(struct.unpack_from('<I', data, at + 96)[0]):
                key = at + 101 + i * 25
                if key + 25 <= at + size and data[key + 8] == 108:
                    item = at + 101 + struct.unpack_from('<I', data,
                                                         key + 17)[0]
                    if data[item + 16] == kind:
                        found.add(data[item + 20])
        return found

    def test_packed(self) -> None:
        for name, kind in (('zlib', 1), ('lzo', 2), ('zstd', 3)):
            img = self.check('btrfs-' + name, 'packed', self.FIRST)
            self.assertEqual(self.packs(img, kind), {0, 1}, name)

    def test_paths(self) -> None:
        img = self.image('btrfs-subvols')
        kernel = b'kernel of the system\n' * 1000
        for path, data in (
                ('/@/vmlinuz', kernel), ('/@/absolute', b'x'),
                ('/@/inner/file', b'inner\n'),
                ('/@/boot/../inner/../../@/boot/one', b'x'),
                ('/@snapshots/1/snapshot/absolute', b'snapshot\n')):
            r = fscheck(img, 'find', path)
            self.assertEqual(r.stdout.splitlines()[1:], [
                f'F {path} {len(data)} {hashlib.sha256(data).hexdigest()} 0'])
        for path in ('/boot/one', '/@/@home', '/@/inner/file/x',
                     '/@snapshots/1/snapshot/inner/file'):
            r = fscheck(img, 'find', path)
            self.assertEqual(r.stdout.splitlines()[1:], ['status 1'], path)

    def test_nested_subvolume_in_snapshot(self) -> None:
        """Linux shows an empty directory there."""
        r = fscheck(self.image('btrfs-subvols'))
        lines = r.stdout.splitlines()
        self.assertIn('D /@snapshots/1/snapshot/inner', lines)
        self.assertFalse([x for x in lines if x.startswith('! ')])

    def test_shared_extent(self) -> None:
        with open(os.path.join(self.trees['packed'], 'text'), 'rb') as f:
            data = f.read()[409600:614400]
        r = fscheck(self.image('btrfs-subvols'), 'find', '/shared')
        self.assertEqual(r.stdout.splitlines()[1:], [
            f'F /shared {len(data)} {hashlib.sha256(data).hexdigest()} 0'])

    def test_systems(self) -> None:
        """The default subvolume, the top, then the subvolumes there. The
        snapshots below @snapshots stay out."""
        r = fscheck(self.image('btrfs-subvols'), 'systems')
        self.assertEqual(r.stdout.splitlines()[1:], [
            'system "/@snapshots/1/snapshot"', 'system ""', 'system "/@"',
            'system "/@home"', 'system "/@snapshots"'])
        r = fscheck(self.image('btrfs'), 'systems')
        self.assertEqual(r.stdout.splitlines()[1:], ['system ""'])

    def test_no_write(self) -> None:
        r = fscheck(self.image('btrfs'), 'where', '/boot/vmlinuz-6.12.1')
        self.assertEqual(r.stdout.splitlines()[1:], ['status 3'])

    def change_super(self, img: str, at: int, value: bytes,
                     start: int = 0) -> None:
        with open(img, 'r+b') as f:
            f.seek(start + self.SUPER)
            data = bytearray(f.read(4096))
            data[at:at + len(value)] = value
            data[:4] = crc32c(bytes(data[32:])).to_bytes(4, 'little')
            f.seek(start + self.SUPER)
            f.write(data)

    def test_refused(self) -> None:
        """Zoned, extent tree v2, and a feature that nobody has defined. A
        superblock with a wrong checksum is no file system."""
        img = self.image('btrfs-mixed')
        with open(img, 'rb') as f:
            f.seek(self.SUPER + 188)
            known = int.from_bytes(f.read(8), 'little')
        for bit in (12, 13, 40):
            self.change_super(img, 188, (known | 1 << bit).to_bytes(8,
                                                                    'little'))
            self.assertEqual(fscheck(img).stdout, 'mount 3\n')
        self.change_super(img, 188, known.to_bytes(8, 'little'))
        self.assertIn('mount btrfs', fscheck(img).stdout)
        with open(img, 'r+b') as f:
            f.seek(self.SUPER + 299)
            f.write(b'M')
        self.assertEqual(fscheck(img).stdout, 'mount 1\n')

    # ---- several disks

    def disks(self, img: str, number: int, tree: str) -> None:
        r = fscheck(img, 'btrfs')
        self.assertEqual(r.returncode, 0, r.stdout[-500:] + r.stderr[-2000:])
        lines = r.stdout.splitlines()
        self.assertEqual(lines[0], f'mount btrfs uuid=0000000{number}{self.ID}')
        self.assertEqual(sorted(lines[1:]), expected(self.trees[tree]))

    def test_disks(self) -> None:
        for name, number, tree in (('raid0', 1, 'packed'), ('raid10', 2, 'lv'),
                                   ('raid1c3', 3, 'lv')):
            with self.subTest(name):
                self.disks(self.image('btrfs-' + name), number, tree)

    @staticmethod
    def start(img: str, disk: int) -> int:
        """The first byte of a partition of the GPT."""
        with open(img, 'rb') as f:
            f.seek(1024 + 128 * disk + 32)
            return int.from_bytes(f.read(8), 'little') * 512

    def lose(self, img: str, *disks: int) -> None:
        for disk in disks:
            with open(img, 'r+b') as f:
                f.seek(self.start(img, disk))
                f.write(bytes(130 << 20))

    def test_lost_disks(self) -> None:
        img = self.image('btrfs-raid1c3')
        self.lose(img, 0, 2)
        self.disks(img, 3, 'lv')
        img = self.image('btrfs-raid10')
        self.lose(img, 1)
        self.disks(img, 2, 'lv')

    def test_lost_stripe(self) -> None:
        """The names are there twice, the data is not."""
        img = self.image('btrfs-raid0')
        self.lose(img, 1)
        r = fscheck(img, 'btrfs')
        self.assertEqual(r.stderr, '')
        for line in r.stdout.splitlines()[1:]:
            self.assertTrue(line in expected(self.trees['packed']) or
                            line.endswith(' 2'), line)

    def test_old_disk(self) -> None:
        """The first disk was away for a while: its superblock is older, and
        its data is not what the file has now."""
        img = self.image('btrfs-raid1c3')
        first = self.start(img, 0)
        self.change_super(img, 72, (3).to_bytes(8, 'little'), first)
        with open(img, 'r+b') as f:
            f.seek(first)
            data = f.read(130 << 20)
            for match in re.finditer(rb'(?:\d{7}\n){512}', data):
                f.seek(first + match.start())
                f.write(b'old data' * 512)
        self.disks(img, 3, 'lv')

    def test_parity_refused(self) -> None:
        r = fscheck(self.image('btrfs-raid5'), 'btrfs')
        self.assertIn(' 1500000 ', r.stdout)
        self.assertRegex(r.stdout, r'F /vmlinuz 1500000 [0-9a-f]+ 3\n')

    def test_member_alone(self) -> None:
        """A volume on several disks cannot be read through one of them."""
        img = self.image('btrfs-raid0')
        with open(img, 'rb') as f:
            f.seek(self.start(img, 0))
            data = f.read(130 << 20)
        with open(img, 'wb') as f:
            f.write(data)
        self.assertEqual(fscheck(img).stdout, 'mount 3\n')

    def test_damaged(self) -> None:
        """Without checksums, or nearly every damage would stop at them. KAM
        does not know the kind 1."""
        for name in ('mixed', 'zlib', 'lzo', 'zstd', 'subvols'):
            img = self.image('btrfs-' + name)
            self.change_super(img, 196, b'\1')
            self.fuzz(img, 1000)


class NtfsTest(FixtureTest):
    FIRST = 'ntfs uuid=5C26993AAC30424A label=my label'

    def test_plain(self) -> None:
        img = self.image('ntfs')
        r = fscheck(img)
        self.assertEqual(r.returncode, 0, r.stdout[-500:] + r.stderr[-2000:])
        lines = r.stdout.splitlines()
        self.assertEqual(lines[0], 'mount ' + self.FIRST)
        packed = [x for x in lines[1:] if x.split()[1].startswith('/packed')]
        self.assertEqual(sorted(x for x in lines[1:] if x not in packed),
                         expected(self.trees['win']))
        # A compressed file is seen, but not read as if it were plain.
        self.assertEqual(packed[0], 'D /packed')
        self.assertRegex(packed[1], '^F /packed/text 126000 .* 3$')

    def test_small_clusters(self) -> None:
        self.check('ntfs-512', 'win', self.FIRST)

    def test_large_clusters(self) -> None:
        self.check('ntfs-64k', 'win', self.FIRST)

    def test_paths(self) -> None:
        img = self.image('ntfs-small')
        for path, want in (('/ISO/A.CONF', 'F /ISO/A.CONF 23 '),
                           ('/iso/b.conf', 'status 1'),
                           ('/$MFT', 'status 1')):
            r = fscheck(img, 'find', path)
            self.assertTrue(r.stdout.splitlines()[1].startswith(want), path)

    def test_no_write(self) -> None:
        """The file system has a journal."""
        r = fscheck(self.image('ntfs-small'), 'where', '/vmlinuz')
        self.assertEqual(r.stdout.splitlines()[1:], ['status 3'])

    def test_damaged(self) -> None:
        self.fuzz(self.check('ntfs-small', 'winsmall', self.FIRST))


class ExfatTest(FixtureTest):
    FIRST = 'exfat uuid=1234-ABCD label=my label'

    def test_plain(self) -> None:
        self.check('exfat', 'win', self.FIRST)

    def test_write_place(self) -> None:
        img = self.image('exfat-small')
        r = fscheck(img, 'where', '/VMLINUZ')
        sector = int(r.stdout.split('sector ')[1])
        with open(os.path.join(self.trees['winsmall'], 'vmlinuz'), 'rb') as f:
            want = f.read(512)
        with open(img, 'rb') as f:
            f.seek(sector * 512)
            self.assertEqual(f.read(512), want)

    def test_damaged(self) -> None:
        self.fuzz(self.check('exfat-small', 'winsmall', self.FIRST))


class LvmTest(FixtureTest):
    """Volumes of one group on two partitions of a disk."""
    # first, between, a.b-c_d+e (striped), mirror, spread
    IDS = [f'0000000{n}-ac30-424a-9c4b-faec4434d234' for n in range(1, 6)]

    def volumes(self, img: str) -> Dict[str, List[str]]:
        """The first line and the files of each volume, by its UUID."""
        r = fscheck(img, 'lvm')
        self.assertEqual(r.stderr, '')
        found: Dict[str, List[str]] = {}
        lines: List[str] = []
        for line in r.stdout.splitlines()[1:]:
            if line.startswith('mount '):
                lines = found.setdefault(line.split('uuid=')[1][:36], [])
            if line != 'skipped':
                lines.append(line)
        return found

    def intact(self, lines: List[str]) -> None:
        files = [x for x in lines[1:] if not x.startswith('sector ') and
                 x != 'D /lost+found']
        self.assertEqual(sorted(files), expected(self.trees['lv']))

    def test_volumes(self) -> None:
        img = self.image('lvm')
        self.assertTrue(self.wraps(img))
        found = self.volumes(img)
        self.assertEqual(sorted(found), [self.IDS[i] for i in (0, 1, 2, 4)])
        for lines in found.values():
            self.intact(lines)
        self.assertIn('segments=2', found[self.IDS[0]][0])
        self.assertIn('segments=2', found[self.IDS[4]][0])

    @staticmethod
    def start(img: str, part: int) -> int:
        with open(img, 'rb') as f:
            f.seek(446 + 16 * part + 8)
            return int.from_bytes(f.read(4), 'little') * 512

    def wraps(self, img: str) -> bool:
        with open(img, 'rb') as f:
            f.seek(self.start(img, 0) + 4096 + 32)
            area, at, size = (int.from_bytes(f.read(8), 'little')
                              for _ in range(3))
        return bool(at + size > area)

    def test_write_in_place(self) -> None:
        """The sector of the drive with the first bytes of a file."""
        img = self.image('lvm')
        with open(os.path.join(self.trees['lv'], 'vmlinuz'), 'rb') as f:
            want = f.read(512)
        for lines in self.volumes(img).values():
            sector = int(lines[1].split()[1])
            with open(img, 'rb') as f:
                f.seek(sector * 512)
                self.assertEqual(f.read(512), want)

    def test_missing_disk(self) -> None:
        """Only what lies on the first partition alone is left."""
        img = self.image('lvm')
        with open(img, 'r+b') as f:
            f.seek(446 + 16)
            f.write(bytes(16))
        found = self.volumes(img)
        self.assertEqual(sorted(found), self.IDS[:2])
        for lines in found.values():
            self.intact(lines)

    def test_torn_text(self) -> None:
        """A text with a wrong checksum does not count. The other disk has
        the same one."""
        img = self.image('lvm')
        with open(img, 'r+b') as f:
            f.seek(self.start(img, 0) + 4096 + 600)
            f.write(b'}')
        self.assertEqual(len(self.volumes(img)), 4)

    def test_damaged(self) -> None:
        r = fscheck(self.image('lvm'), 'lvmfuzz', '1', str(FUZZ_RUNS))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr[-3000:])
        self.assertNotIn(' 0 volumes', r.stdout)


class IsoTest(FixtureTest):
    """Images of xorriso and genisoimage (tests/mkisofixtures.sh)."""
    FIRST = 'iso9660 uuid= label=my label'
    BLOCK = 2048

    def files(self, name: str) -> List[str]:
        r = fscheck(self.image(name))
        self.assertEqual(r.returncode, 0, r.stdout[-500:] + r.stderr[-2000:])
        lines = r.stdout.splitlines()
        self.assertEqual(lines[0], 'mount ' + self.FIRST)
        return sorted(lines[1:])

    def test_rock_ridge(self) -> None:
        self.check('iso-rock', 'full', self.FIRST)

    def test_rock_ridge_of_genisoimage(self) -> None:
        want = [x for x in expected(self.trees['small'])
                if not x.startswith('L /long ')]
        self.assertEqual(self.files('iso-rock2'), want)

    def test_live_system(self) -> None:
        img = self.image('iso-live')
        r = fscheck(img)
        self.assertEqual(r.stdout.splitlines()[0],
                         'mount iso9660 uuid= label=KAM_LIVE')
        # xorriso adds the El Torito catalog.
        self.assertEqual(sorted(x for x in r.stdout.splitlines()[1:]
                                if '/boot.catalog ' not in x),
                         expected(self.trees['live']))

    def test_joliet(self) -> None:
        want = [x for x in expected(self.trees['small'])
                if not x.startswith('L ')]
        self.assertEqual(self.files('iso-joliet'), want)

    def test_plain_names(self) -> None:
        """Such a disc has short names, but the same files."""
        want = [x.split()[2:] for x in expected(self.trees['small'])
                if x.startswith('F ')]
        found = [x.split()[2:] for x in self.files('iso-plain')
                 if x.startswith('F ')]
        self.assertEqual(sorted(found), sorted(want))
        r = fscheck(self.image('iso-plain'), 'find', '/VMLINUZ')
        self.assertIn('F /VMLINUZ 40000 ', r.stdout)

    def test_paths(self) -> None:
        img = self.image('iso-rock')
        kernel = sha(os.path.join(self.trees['full'], 'boot/vmlinuz-6.12.1'))
        one = hashlib.sha256(b'x').hexdigest()
        for path, want in (
                ('/vmlinuz', f'F /vmlinuz 300001 {kernel} 0'),
                ('/boot/twice', f'F /boot/twice 300001 {kernel} 0'),
                ('/longer', f'F /longer 1 {one} 0'),
                ('/BOOT/one', 'status 1'), ('/boot/one/x', 'status 1'),
                ('/dead', 'status 1'), ('/circle', 'status 2')):
            r = fscheck(img, 'find', path)
            self.assertEqual(r.stdout.splitlines()[1:], [want], path)
        r = fscheck(img, 'where', '/boot/vmlinuz-6.12.1')
        self.assertEqual(r.stdout.splitlines()[1:], ['status 3'])

    def record(self, data: bytes, name: bytes) -> int:
        """The directory record of a file, by its ISO9660 name."""
        found = [m.start() - 33 for m in re.finditer(re.escape(name), data)
                 if data[m.start() - 1] == len(name)]
        self.assertEqual(len(found), 1)
        return found[0]

    @staticmethod
    def put(data: bytearray, at: int, fmt: str, *values: int) -> None:
        struct.pack_into(fmt, data, at, *values)

    def test_far_file(self) -> None:
        """A kernel behind the first 4GB of the image."""
        img = self.image('iso-plain')
        with open(img, 'rb') as f:
            data = bytearray(f.read())
        record = self.record(data, b'vmlinuz')
        old = struct.unpack_from('<I', data, record + 2)[0] * self.BLOCK
        kernel = bytes(data[old:old + 40000])
        block = (5 << 30) // self.BLOCK
        self.put(data, record + 2, '<I', block)
        self.put(data, old, '40000x')
        with open(img, 'wb') as f:
            f.write(data)
            f.seek(block * self.BLOCK)
            f.write(kernel)
            f.truncate(block * self.BLOCK + 40960)
        r = fscheck(img, 'find', '/vmlinuz')
        self.assertEqual(r.stdout.splitlines()[1:], [
            f'F /vmlinuz 40000 {hashlib.sha256(kernel).hexdigest()} 0'])

    def parts(self, gap: int) -> str:
        """Files above 4GB have several records: split one that way."""
        img = self.image('iso-plain')
        with open(img, 'rb') as f:
            data = bytearray(f.read())
        record = self.record(data, b'vmlinuz')
        size = data[record]
        block = struct.unpack_from('<I', data, record + 2)[0]
        end = (record // self.BLOCK + 1) * self.BLOCK
        second = bytearray(data[record:record + size])
        self.put(second, 2, '<I', block + 10 + gap)
        self.put(second, 10, '<I', 40000 - 10 * self.BLOCK)
        self.put(data, record + 10, '<I', 10 * self.BLOCK)
        data[record + 25] |= 0x80
        self.assertEqual(data[end - size:end], bytes(size))
        data[record + size:end] = second + data[record + size:end - size]
        with open(img, 'wb') as f:
            f.write(data)
        return fscheck(img, 'find', '/vmlinuz').stdout.splitlines()[1]

    def test_file_in_parts(self) -> None:
        kernel = sha(os.path.join(self.trees['small'], 'vmlinuz'))
        self.assertEqual(self.parts(0), f'F /vmlinuz 40000 {kernel} 0')
        self.assertRegex(self.parts(1), r'F /vmlinuz 40000 [0-9a-f]+ 3$')

    def test_damaged(self) -> None:
        for name in ('iso-rock2', 'iso-joliet', 'iso-plain'):
            self.fuzz(self.image(name))
        self.fuzz(self.image('iso-rock'), 300)


class LuksTest(FixtureTest):
    """Encrypted disks that cryptsetup made. The passphrases are those of
    mkfixtures.py."""
    FIRST, SECOND, THIRD = 'first pass', '\u015fifre two', 'the third one'
    MOUNT = 'mount ext uuid=5c26993a-ac30-424a-9c4b-faec4434d234'

    @staticmethod
    def title(version: int, number: int, label: str = '') -> str:
        return (f'luks{version} uuid=0000000{number}-c0de-424a-9c4b-'
                f'faec4434d234 label={label}: ')

    def answer(self, img: str, password: str) -> str:
        """What KAM says, without the names of the disk."""
        r = fscheck(img, 'luks', password)
        self.assertEqual(r.stderr, '')
        return r.stdout.splitlines()[0].rsplit(': ', 1)[1]

    def opens(self, img: str, password: str, title: str) -> None:
        r = fscheck(img, 'luks', password)
        self.assertEqual(r.returncode, 0, r.stdout[-500:] + r.stderr[-2000:])
        lines = r.stdout.splitlines()
        self.assertEqual(lines[0], title + 'open')
        self.assertTrue(lines[1].startswith(self.MOUNT), lines[1])
        # A write in place is refused.
        self.assertEqual(lines[2], 'status 3')
        self.assertEqual(sorted(x for x in lines[3:] if x != 'D /lost+found'),
                         expected(self.trees['tiny']))

    def test_every_key_derivation(self) -> None:
        """Argon2i, Argon2id with four lanes, PBKDF2, one in each slot."""
        img = self.image('luks2')
        for password in (self.FIRST, self.SECOND, self.THIRD):
            self.opens(img, password, self.title(2, 1, 'my disk'))

    def test_logical_volume_inside(self) -> None:
        """With encrypted sectors of 4KB and a key of 256 bits."""
        self.opens(self.image('luks2-lvm'), self.FIRST,
                   self.title(2, 2, 'my disk'))

    def test_luks1(self) -> None:
        self.opens(self.image('luks1'), self.FIRST, self.title(1, 3))
        img = self.image('luks1-512')  # the first slot is empty
        self.opens(img, self.SECOND, self.title(1, 4))
        self.assertEqual(self.answer(img, self.FIRST), 'wrong passphrase')

    def test_wrong_passphrase(self) -> None:
        for name in ('luks2', 'luks1'):
            img = self.image(name)
            for password in ('', 'first pas', 'first pass ', 'First pass'):
                self.assertEqual(self.answer(img, password),
                                 'wrong passphrase')

    def test_parts(self) -> None:
        for name, unit in (('luks2-lvm', 8), ('luks2', 1)):
            r = fscheck(self.image(name), 'luksread', self.FIRST, '1', '3000')
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr[-2000:])
            self.assertIn(f'in units of {unit}\n', r.stdout)

    @staticmethod
    def change(img: str, edit: Callable[[Any], None],
               copies: int = 2) -> None:
        """Change the text of LUKS2 and sign it."""
        with open(img, 'r+b') as f:
            size = int.from_bytes(f.read(16)[8:], 'big')
            for i in range(copies):
                f.seek(i * size)
                h = bytearray(f.read(size))
                text = json.loads(h[4096:].split(b'\0')[0])
                edit(text)
                new = json.dumps(text).encode()
                h[4096:] = new.ljust(size - 4096, b'\0')
                h[448:512] = bytes(64)
                h[448:480] = hashlib.sha256(h).digest()
                f.seek(i * size)
                f.write(h)

    def refused(self, edit: Callable[[Any], None], answer: str) -> None:
        img = self.image('luks2')
        self.change(img, edit)
        self.assertEqual(self.answer(img, self.FIRST), answer)

    def test_changed_text(self) -> None:
        """The text of another writer: other spaces, no escapes."""
        img = self.image('luks2')
        self.change(img, lambda text: None)
        self.opens(img, self.FIRST, self.title(2, 1, 'my disk'))

    def test_unknown(self) -> None:
        unknown = 'encrypted in a way that KAM does not know'

        def requires(t: Any) -> None:
            t['config']['requirements'] = {'mandatory': ['online-reencrypt-v2']}

        def requires_list(t: Any) -> None:
            t['config']['requirements'] = ['something new']

        def integrity(t: Any) -> None:
            t['segments']['0']['integrity'] = {'type': 'hmac(sha256)'}

        def cipher(t: Any) -> None:
            t['segments']['0']['encryption'] = 'serpent-xts-plain64'

        def two_segments(t: Any) -> None:
            t['segments']['1'] = dict(t['segments']['0'])

        def linear(t: Any) -> None:
            t['segments']['0']['type'] = 'linear'

        for edit in (requires, requires_list, integrity, cipher, two_segments,
                     linear):
            with self.subTest(edit.__name__):
                self.refused(edit, unknown)

    def test_hostile_numbers(self) -> None:
        def memory(t: Any) -> None:  # more than the test has
            for slot in t['keyslots'].values():
                slot['kdf'].update(type='argon2id', memory=1 << 20, time=1,
                                   cpus=4)

        self.refused(memory,
                     'a key slot needs more free memory than there is')

        def kdf(**values: Any) -> Callable[[Any], None]:
            def change(t: Any) -> None:
                t['keyslots']['0']['kdf'].update(values)
            return change

        for values in ({'time': 0}, {'time': 1 << 40}, {'memory': 7},
                       {'memory': 1 << 33}, {'cpus': 0}, {'cpus': 9},
                       {'salt': ''}, {'salt': 'A' * 400}):
            with self.subTest(str(values)):
                self.refused(kdf(**values),
                             'encrypted in a way that KAM does not know')

        def area(t: Any) -> None:
            t['keyslots']['0']['area']['offset'] = str(1 << 62)

        self.refused(area, 'the header is damaged')

        def data(t: Any) -> None:
            t['segments']['0']['offset'] = str(1 << 40)

        self.refused(data, 'the header is damaged')

    def test_ignored_slot(self) -> None:
        """Priority 0: only for a caller that names the slot."""
        def ignore(t: Any) -> None:
            t['keyslots']['0']['priority'] = 0

        self.refused(ignore, 'wrong passphrase')

    def damage(self, img: str, at: int) -> None:
        with open(img, 'r+b') as f:
            f.seek(at)
            f.write(b'\xff')

    def test_one_copy_is_enough(self) -> None:
        """A byte of the text, or the size in the first copy."""
        for at in (4200, 8, 0x4000 + 4200):
            img = self.image('luks2')
            self.damage(img, at)
            self.opens(img, self.FIRST, self.title(2, 1, 'my disk'))
        img = self.image('luks2')
        for at in (4200, 0x4000 + 4200):
            self.damage(img, at)
        self.assertEqual(self.answer(img, self.FIRST),
                         'the header is damaged')

    def test_newer_copy_counts(self) -> None:
        img = self.image('luks2')

        def newer(t: Any) -> None:
            del t['keyslots']['0']
            t['digests']['0']['keyslots'].remove('0')

        with open(img, 'r+b') as f:
            f.seek(0x4000 + 16)
            seqid = int.from_bytes(f.read(8), 'big')
        self.assertEqual(self.answer(img, self.FIRST), 'open')
        self.change(img, newer, 1)
        self.assertEqual(self.answer(img, self.FIRST), 'wrong passphrase')
        with open(img, 'r+b') as f:  # now the second one is newer
            f.seek(0x4000)
            h = bytearray(f.read(0x4000))
            h[16:24] = (seqid + 1).to_bytes(8, 'big')
            h[448:512] = bytes(64)
            h[448:480] = hashlib.sha256(h).digest()
            f.seek(0x4000)
            f.write(h)
        self.assertEqual(self.answer(img, self.FIRST), 'open')

    def test_damaged(self) -> None:
        for name, runs in (('luks2', 1500), ('luks1', 300)):
            r = fscheck(self.image(name), 'luksfuzz', self.FIRST, '1',
                        str(runs))
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr[-3000:])
            self.assertNotIn(' 0 opened', r.stdout)


if __name__ == '__main__':
    FSCHECK, MKE2FS = sys.argv[1:3]
    unittest.main(argv=sys.argv[:1])

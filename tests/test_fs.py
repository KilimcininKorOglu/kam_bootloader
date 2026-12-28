#!/usr/bin/env python3
"""Checks the file system readers against images of the real tools.

A directory with known files goes into an image. fscheck (tests/fscheck.c)
lists that image with the code of the loader, and every name, size, content
and link has to match the directory. Then the image is damaged at random.
Usage: test_fs.py FSCHECK MKE2FS
"""
import hashlib
import os
import random
import subprocess
import sys
import tempfile
import unittest
from typing import Dict, List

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


if __name__ == '__main__':
    FSCHECK, MKE2FS = sys.argv[1:3]
    unittest.main(argv=sys.argv[:1])

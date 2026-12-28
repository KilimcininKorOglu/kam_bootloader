#!/usr/bin/env python3
"""mkfixtures.py: make the disk images in tests/images with a real Linux.

The host tests read these images. macOS and a plain container cannot write
such file systems, so a Debian in QEMU does it, on disks that are files. Run
this only for a new image or a change of fixture_tree.py.

IMAGE is debian-13-genericcloud-amd64.raw, it is never changed. PACKAGES has
the .deb files that it lacks: xfsprogs, btrfs-progs, lvm2, cryptsetup-bin and
what they depend on.
Usage: mkfixtures.py --image IMAGE --packages DIR --e2fsprogs DIR [NAME...]
"""
import argparse
import lzma
import os
import shutil
import sys
import tempfile
from typing import Dict, List, Tuple

import test_install

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'images')
UUID = '5c26993a-ac30-424a-9c4b-faec4434d234'
PER_JOB = 6

# mkfs.xfs makes nothing below 300MB, except for the tests of XFS itself.
XFS = ('TEST_DIR=/mnt TEST_DEV=$D QA_CHECK_FS=true '
       f'mkfs.xfs -q -f -L "my label" -m uuid={UUID}')
FILL = ('mount $D /mnt\npython3 /run/job/packages/fixture_tree.py /mnt {}\n'
        'umount /mnt\n')

# Two physical volumes with 64KB for the text of the group. It changes until
# the text goes over the end of that ring and on at its start.
LVM = '''
modprobe -a dm-raid dm-thin-pool || true
printf 'label: dos\\n,48M,8e\\n,,8e\\n' | sfdisk -q $D
udevadm settle
pvcreate -qq -y --metadatasize 64k --dataalignment 64k ${D}1 ${D}2
vgcreate -qq -s 1M vg0 ${D}1 ${D}2
lvcreate -qq -y -n first -L 12M vg0 ${D}1
lvcreate -qq -y -n between -L 4M vg0 ${D}1
lvextend -qq -L +8M vg0/first ${D}1
lvcreate -qq -y -n a.b-c_d+e -i 2 -I 64k -L 16M vg0
lvcreate -qq -y -n mirror --type raid1 -m 1 -L 4M vg0
lvcreate -qq -y -n spread -L 4M vg0 ${D}1
lvextend -qq -L +6M vg0/spread ${D}2
n=1
for lv in first between a.b-c_d+e mirror spread; do
    mkfs.ext4 -q -b 1024 -U 0000000$n-ac30-424a-9c4b-faec4434d234 /dev/vg0/$lv
    mount /dev/vg0/$lv /mnt
    python3 /run/job/packages/fixture_tree.py /mnt lv
    umount /mnt
    n=$((n + 1))
done
wraps() { python3 /run/job/packages/fixture_tree.py ${D}1 wraps; }
i=0
until sync && blockdev --flushbufs ${D}1 && wraps; do
    vgchange -qq --addtag round$i vg0
    i=$((i + 1))
    [ $i -lt 400 ]
done
vgchange -qq -an vg0
'''

# A group on the whole disk, whose volume is in two pieces.
LVM_ONE = '''
pvcreate -qq -y $D
vgcreate -qq -s 1M {0} $D
lvcreate -qq -y -n system -L {1}M {0}
lvcreate -qq -y -n other -L 4M {0}
lvextend -qq -l +100%FREE {0}/system
mkfs.ext4 -q -U ''' + UUID + ''' /dev/{0}/system
'''

# Name: size in MB, tree, and the commands that make the disk $D.
IMAGES: Dict[str, Tuple[int, str]] = {
    'xfs-v5': (64, XFS + ' $D\n' + FILL.format('full')),
    'xfs-1k': (64, XFS + ' -b size=1024 $D\n' + FILL.format('full')),
    'xfs-dir64k': (64, XFS + ' -n size=65536 $D\n' + FILL.format('full')),
    'xfs-v4': (64, XFS + ',crc=0 -n ftype=0 $D\n' + FILL.format('full')),
    'xfs-v4-512': (64, XFS + ',crc=0 -b size=512 $D\n' + FILL.format('full')),
    'xfs-small': (32, XFS + ' -b size=1024 $D\n' + FILL.format('small')),
    'xfs-small4': (32, XFS + ',crc=0 $D\n' + FILL.format('small')),
    'xfs-empty': (160, XFS + ' $D\n'),
    'xfs-boot': (32, XFS + ' $D\n' + FILL.format('boot')),
    'lvm': (96, LVM),
    'lvm-boot': (32, LVM_ONE.format('vgboot', 10) +
                 FILL.format('boot').replace('$D', '/dev/vgboot/system') +
                 'vgchange -qq -an vgboot\n'),
    'lvm-empty': (200, LVM_ONE.format('vgempty', 60) +
                  'vgchange -qq -an vgempty\n'),
}


def make(a: argparse.Namespace, work: str, names: List[str]) -> None:
    """One start of the guest. The disks come behind its own and the job."""
    m = test_install.Machine(a, work, names[0])
    script = 'dpkg -i /run/job/packages/*.deb > /dev/null\n'
    for i, name in enumerate(names):
        size, commands = IMAGES[name]
        disk = m.path(name)
        with open(disk, 'wb') as f:
            f.truncate(size << 20)
        m.more.append(('raw', disk))
        script += f'D=/dev/vd{chr(ord("c") + i)}\n{commands}'
    m.job('make', script + 'sync\n', direct=True)
    for name in names:
        with open(m.path(name), 'rb') as f:
            packed = lzma.compress(f.read(), preset=9 | lzma.PRESET_EXTREME)
        with open(os.path.join(OUT, name + '.img.xz'), 'wb') as f:
            f.write(packed)
        print(f'{name}: {len(packed)} bytes')


def main() -> int:
    ap = argparse.ArgumentParser()
    for option in ('image', 'packages', 'e2fsprogs'):
        ap.add_argument('--' + option, required=True)
    ap.add_argument('name', nargs='*')
    a = ap.parse_args()
    names = a.name or list(IMAGES)
    os.makedirs(OUT, exist_ok=True)
    a.kam = os.path.join(HERE, 'fixture_tree.py')  # goes to the guest too
    work = tempfile.mkdtemp(prefix='kam-fixtures-')
    try:
        test_install.prepare(a, work)
        for i in range(0, len(names), PER_JOB):
            make(a, work, names[i:i + PER_JOB])
    except test_install.Failed as e:
        print(f'FAIL: {e}\nthe logs are in {work}')
        return 1
    shutil.rmtree(work)
    return 0


if __name__ == '__main__':
    sys.exit(main())

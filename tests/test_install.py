#!/usr/bin/env python3
"""test_install.py: install KAM into a real Debian in QEMU, start the system
with it, take it away again and start the system with its own boot loader.

IMAGE is a raw Debian 13 cloud image for amd64 (debian-13-genericcloud), it
is never changed. PACKAGES is a directory with the .deb files of efibootmgr,
libefiboot1t64, libefivar1t64 and sbsigntool.
Usage: test_install.py --image IMAGE --packages DIR --build build
           --firmware CODE.fd --vars VARS.fd --e2fsprogs DIR [CASE...]
Cases: bios uefi refuse secboot (needs build/shim). They run side by side.
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import uuid
from concurrent.futures import ThreadPoolExecutor
from typing import Callable, Dict, List, Tuple

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(HERE, '..', 'tools')
INSTALL = os.path.join(HERE, '..', 'install')
SECTOR = 512
ROOT_TYPE = uuid.UUID('4f68bce3-e8cd-4db1-96e7-fbcaf984b709')  # x86-64
OPTIONS = 'ro console=ttyS0 cloud-init=disabled'

# "! command" does not stop a script that runs with set -e.
FAILS = 'fails() { if "$@"; then echo "must fail: $*"; exit 1; fi; }\n'

# The first job of every case. The service runs job.sh of a volume with the
# label KAMJOB at each later start that has one.
SETUP = r'''
mount -o remount,rw /
mount /boot/efi
dpkg -i /run/job/packages/*.deb
mkdir -p /usr/lib/kam /etc/initramfs/post-update.d
cp /run/job/kam/* /usr/lib/kam/
ln -s /usr/lib/kam/kam-install /usr/sbin/kam-install
for d in kernel/postinst.d kernel/postrm.d initramfs/post-update.d; do
    cp /run/job/kam/kernel-hook /etc/$d/zz-kam
done
systemctl mask -q ssh ssh.socket e2scrub_reap unattended-upgrades
cat > /usr/local/sbin/kam-job <<'END'
#!/bin/sh
udevadm settle
[ -e /dev/disk/by-label/KAMJOB ] || exit 0
mkdir -p /run/job
mount LABEL=KAMJOB /run/job
{
    echo JOB-START
    PATH=/usr/sbin:/usr/bin:/sbin:/bin sh -eux /run/job/job.sh
    echo "JOB-EXIT $?"
} > /run/job.log 2>&1
# The login on the serial port cuts off everybody who had it open.
cat /run/job.log > /dev/ttyS0
sync
sleep 1
systemctl poweroff -f
END
chmod +x /usr/local/sbin/kam-job
printf '%s\n' '[Unit]' 'After=local-fs.target' '[Service]' 'Type=oneshot' \
    'ExecStart=/usr/local/sbin/kam-job' '[Install]' \
    'WantedBy=multi-user.target' > /etc/systemd/system/kam-job.service
systemctl enable -q kam-job.service
sed -i 's/ ro / ro cloud-init=disabled /' /boot/grub/grub.cfg
dd if=/dev/vda bs=512 count=8191 of=/root/start
'''

# The menu follows the kernels: one comes, one goes.
HOOKS = r'''
cp /boot/vmlinuz-6.* /boot/vmlinuz-6.99.0-test
echo x > /boot/initrd.img-6.99.0-test
/etc/initramfs/post-update.d/zz-kam 6.99.0-test
grep -qx 'initrd /boot/initrd.img-6.99.0-test' \
    /boot/loader/entries/kam-6.99.0-test.conf
rm /boot/vmlinuz-6.99.0-test /boot/initrd.img-6.99.0-test
/etc/kernel/postrm.d/zz-kam 6.99.0-test
[ ! -e /boot/loader/entries/kam-6.99.0-test.conf ]
[ "$(ls /boot/loader/entries | wc -l)" = 1 ]
'''

UNINSTALL = r'''
kam-install uninstall
kam-install status | grep 'not installed'
dd if=/dev/vda bs=512 count=8191 of=/root/now
cmp /root/now /root/start
[ -z "$(ls /boot/loader/entries)" ]
[ ! -e /boot/efi/EFI/KAM ]
[ -s /etc/kernel/cmdline ]
'''
NO_ENTRY = 'efibootmgr > /root/efi\nfails grep KAM /root/efi\n'

# Outside of the boot code only empty sectors change on BIOS.
BIOS = r'''
kam-install install
kam-install install
kam-install status | grep 'KAM starts from /dev/vda'
dd if=/dev/vda bs=512 count=8191 of=/root/now
cmp -i 440 -n 72 /root/now /root/start
cmp -l /root/now /root/start > /root/diff || true
[ -s /root/diff ]
awk '$1 > 440 && $3 != 0 { bad = 1 } END { exit bad }' /root/diff
# By hand, from a rescue system: the saved boot code gives the old sector.
dd if=/var/lib/kam/mbr.before of=/root/now bs=440 count=1 conv=notrunc
cmp -n 512 /root/now /root/start
''' + HOOKS

UEFI = r'''
kam-install install
kam-install install
kam-install status | grep 'KAM is the first boot entry'
[ "$(efibootmgr | grep -c 'KAM')" = 1 ]
cmp /boot/efi/EFI/KAM/grubx64.efi /usr/lib/kam/BOOTX64.EFI
''' + HOOKS

# Disks that KAM cannot be installed on. Each one takes the place of /boot:
# the first partition too near to the start, GPT without a BIOS boot
# partition, a gap that something uses, no partition table, and a file system
# that KAM cannot read. Nothing may be written.
REFUSE = r'''
echo "root=/dev/vda1 ro" > /etc/kernel/cmdline
refused() { # DISK VOLUME SECTORS MESSAGE
    dd if="$1" bs=512 count="$3" of=/root/disk1
    mount "$2" /boot
    fails kam-install install --bios > /root/out 2>&1
    cat /root/out
    grep "$4" /root/out
    [ ! -e /boot/loader ]
    [ ! -e /boot/KAM ]
    [ ! -e /var/lib/kam ]
    umount /boot
    dd if="$1" bs=512 count="$3" of=/root/disk2
    cmp /root/disk1 /root/disk2
}
refused /dev/vdc /dev/vdc1 63 'no room for KAM'
refused /dev/vdd /dev/vdd2 4096 'has no BIOS boot partition'
refused /dev/vde /dev/vde1 2048 'no room for KAM'
refused /dev/vdf /dev/vdf 2 'plain partitions only'
mount -t tmpfs none /boot
fails kam-install install --bios > /root/out 2>&1
grep 'which KAM cannot read' /root/out
[ -z "$(ls -A /boot)" ]
umount /boot
fails setpriv --reuid=65534 kam-install install
fails kam-install uninstall
fails kam-install install --uefi
kam-install entries
kam-install update
[ ! -e /boot/loader ]
[ ! -e /var/lib/kam ]
'''

KEY_ASKED = r'''
mokutil --sb-state | grep enabled
: > /root/empty
fails kam-install install --mok-hash /root/empty
[ ! -e /var/lib/kam ]
order=$(efibootmgr | grep BootOrder)
mokutil --generate-hash=kamtest > /root/hash
kam-install install --mok-hash /root/hash
kam-install status | grep waiting
[ "$(efibootmgr | grep BootOrder)" = "$order" ]
[ "$(stat -c %a /var/lib/kam/kam.key)" = 600 ]
[ "$(stat -c %a /var/lib/kam)" = 700 ]
'''
KEY_KNOWN = r'''
kam-install install
kam-install status | grep 'KAM is the first boot entry'
kam-install update
'''
CONFIRM = ['Press any key', r'\r', 'Enroll MOK', r'\d\r', 'Continue', r'\d\r',
           'Enroll the key(s)?', r'\d\r', 'Password', r'kamtest\r', 'Reboot',
           r'\r', 'GRUB', '', 'login:']
WITH_KAM = ['Booting 1 in', '', 'login:']
WITH_GRUB = ['GRUB', '', 'login:']


class Failed(Exception):
    pass


def run(cmd: List[str]) -> str:
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    out = p.stdout.decode('utf-8', 'replace')
    if p.returncode:
        raise Failed(f'{cmd[0]}: {out[-1500:]}')
    return out


def root_partition(image: str) -> Tuple[int, int, str]:
    """First sector, number of sectors and ID of the root partition."""
    with open(image, 'rb') as f:
        f.seek(SECTOR + 72)
        f.seek(struct.unpack('<Q', f.read(8))[0] * SECTOR)
        table = f.read(128 * 128)
    for at in range(0, len(table), 128):
        if table[at:at + 16] == ROOT_TYPE.bytes_le:
            first, last = struct.unpack_from('<QQ', table, at + 32)
            return (first, last - first + 1,
                    str(uuid.UUID(bytes_le=table[at + 16:at + 32])))
    raise Failed('the image has no x86-64 root partition')


def mbr_disk(path: str, data: bytes, start: int, fill: int) -> None:
    """A disk with one partition. fill goes into every byte of the gap."""
    entry = struct.pack('<B3sB3sII', 0, b'\xff' * 3, 0x83, b'\xff' * 3, start,
                        len(data) // SECTOR)
    with open(path, 'wb') as f:
        f.write(bytes(440) + b'KAMT\0\0' + entry + bytes(48) + b'\x55\xaa' +
                bytes([fill]) * ((start - 1) * SECTOR) + data)


def gpt_disk(path: str, data: bytes) -> None:
    """The layout of a GPT disk from mkusb.py, but no partition for BIOS."""
    sys.path.insert(0, TOOLS)
    import mkusb  # pylint: disable=import-outside-toplevel
    mkusb.TYPE_BIOS_BOOT = '0FC63DAF-8483-4772-8E79-3D69D8477DE4'
    with open(path, 'wb') as f:
        f.write(mkusb.build_gpt(bytes(510) + b'\x55\xaa', bytes(SECTOR), data))


class Machine:
    """A machine whose disk starts as the image, with the ways to start it."""

    def __init__(self, a: argparse.Namespace, work: str, name: str) -> None:
        self.a = a
        self.work = work
        self.dir = os.path.join(work, name)
        os.mkdir(self.dir)
        self.disk = self.path('disk.qcow2')
        run(['qemu-img', 'create', '-q', '-f', 'qcow2', '-F', 'raw', '-b',
             os.path.abspath(a.image), self.disk])
        self.firmware: List[str] = []
        self.more: List[str] = []

    def path(self, name: str) -> str:
        return os.path.join(self.dir, name)

    def use_uefi(self, code: str, variables: str, secure: bool) -> None:
        own = self.path('vars.fd')
        shutil.copyfile(variables, own)
        self.firmware = ['-machine', 'q35,smm=on' if secure else 'q35']
        if secure:
            self.firmware += ['-global',
                              'driver=cfi.pflash01,property=secure,value=on']
        self.firmware += [
            '-drive', f'if=pflash,format=raw,unit=0,readonly=on,file={code}',
            '-drive', f'if=pflash,format=raw,unit=1,file={own}']

    def command(self, extra: List[str]) -> List[str]:
        return (['qemu-system-x86_64', '-m', '1024', '-smp', '2',
                 '-nographic', '-net', 'none'] + self.firmware +
                ['-drive', f'if=virtio,format=qcow2,file={self.disk}'] + extra)

    def boot(self, name: str, steps: List[str]) -> None:
        run([sys.executable, os.path.join(TOOLS, 'expect_boot.py'),
             self.path(name + '.log'), '300'] + steps + ['--'] +
            self.command([]))

    def job(self, name: str, script: str, direct: bool = False) -> None:
        """Run a script as root in the system. It must end with 0. direct
        starts the kernel without the boot loader of the disk."""
        tree = self.path(name)
        os.mkdir(tree)
        with open(os.path.join(tree, 'job.sh'), 'w', encoding='ascii') as f:
            f.write(FAILS + script)
        if direct:
            shutil.copytree(self.a.packages, os.path.join(tree, 'packages'))
            shutil.copytree(self.a.payload, os.path.join(tree, 'kam'))
        volume = self.make_ext4(name + '.img', tree, '32M', 'KAMJOB')
        extra = ['-no-reboot', '-drive', f'if=virtio,format=raw,file={volume}']
        for disk in self.more:
            extra += ['-drive', f'if=virtio,format=raw,file={disk}']
        self.wait(name, self.command(
            extra + (self.direct_boot() if direct else [])))

    def make_ext4(self, name: str, tree: str, size: str, label: str) -> str:
        volume = self.path(name)
        run([os.path.join(self.a.e2fsprogs, 'mke2fs'), '-q', '-F', '-t',
             'ext4', '-L', label, '-d', tree, volume, size])
        return volume

    def direct_boot(self) -> List[str]:
        shell = ('mkdir -p /run/job; mount LABEL=KAMJOB /run/job; '
                 'echo JOB-START; sh -eu /run/job/job.sh; '
                 'echo JOB-EXIT $$?; sync')
        return ['-kernel', os.path.join(self.work, 'vmlinuz'),
                '-initrd', os.path.join(self.work, 'initrd'), '-append',
                f'root=PARTUUID={self.a.root} {OPTIONS} '
                'systemd.unit=kernel-command-line.service '
                'systemd.run_success_action=poweroff-force '
                f'systemd.run="/bin/sh -c \'{shell}\'"']

    def wait(self, name: str, command: List[str]) -> None:
        log = self.path(name + '.log')
        with open(log, 'wb') as out:
            subprocess.run(command, stdin=subprocess.DEVNULL, stdout=out,
                           stderr=subprocess.STDOUT, timeout=300, check=True)
        with open(log, 'rb') as f:
            text = f.read().replace(b'\0', b'').decode('utf-8', 'replace')
        if not re.search(r'JOB-EXIT 0\b', text):
            job = text.partition('JOB-START')[2].partition('JOB-EXIT')[0]
            raise Failed(f'job {name} in {log}:\n{job[-3000:]}')


def options_line(a: argparse.Namespace) -> str:
    return (f"echo 'root=PARTUUID={a.root} {OPTIONS}' > "
            '/etc/kernel/cmdline\n')


def cycle(m: Machine, install: str, uninstall: str) -> None:
    m.job('setup', SETUP, direct=True)
    m.job('install', options_line(m.a) + install)
    m.boot('kam', WITH_KAM)
    m.job('uninstall', uninstall)
    m.boot('grub', WITH_GRUB)


def case_bios(m: Machine) -> None:
    cycle(m, BIOS, UNINSTALL)


def case_uefi(m: Machine) -> None:
    m.use_uefi(m.a.firmware, m.a.vars, False)
    cycle(m, UEFI, UNINSTALL + NO_ENTRY)


def case_refuse(m: Machine) -> None:
    tree = m.path('tree')
    os.mkdir(tree)
    for name in ('vmlinuz-1', 'initrd.img-1'):
        with open(os.path.join(tree, name), 'w', encoding='ascii') as f:
            f.write('x')
    volume = m.make_ext4('boot.ext4', tree, '8M', 'other-boot')
    with open(volume, 'rb') as f:
        data = f.read()
    disks = [m.path(n) for n in ('near.img', 'gpt.img', 'full.img')]
    mbr_disk(disks[0], data, 63, 0)
    gpt_disk(disks[1], data)
    mbr_disk(disks[2], data, 2048, 0xAA)
    m.job('setup', SETUP, direct=True)
    m.more = disks + [volume]
    m.job('refuse', REFUSE)


def case_secboot(m: Machine) -> None:
    shim = os.path.join(m.a.build, 'shim')
    m.job('setup', SETUP, direct=True)
    m.use_uefi(os.path.join(shim, 'OVMF_CODE_4M.secboot.fd'),
               os.path.join(shim, 'OVMF_VARS_4M.ms.fd'), True)
    m.job('asked', options_line(m.a) + KEY_ASKED)
    m.boot('confirm', CONFIRM)
    m.job('known', KEY_KNOWN)
    m.boot('kam', WITH_KAM)
    m.job('uninstall', UNINSTALL + NO_ENTRY)


CASES: Dict[str, Callable[[Machine], None]] = {
    'bios': case_bios, 'uefi': case_uefi, 'refuse': case_refuse,
    'secboot': case_secboot}


def parse_args() -> argparse.Namespace:
    ap = argparse.ArgumentParser()
    for name in ('image', 'packages', 'build', 'firmware', 'vars',
                 'e2fsprogs'):
        ap.add_argument('--' + name, required=True)
    ap.add_argument('case', nargs='*')
    a = ap.parse_args()
    a.case = a.case or list(CASES)
    unknown = set(a.case) - set(CASES)
    if unknown:
        ap.error(f'unknown case: {", ".join(sorted(unknown))}')
    return a


def prepare(a: argparse.Namespace, work: str) -> None:
    """The kernel of the image, and the files that a package would have."""
    first, count, a.root = root_partition(a.image)
    volume = os.path.join(work, 'root.img')
    run(['dd', f'if={a.image}', f'of={volume}', 'bs=512', f'skip={first}',
         f'count={count}'])
    debugfs = os.path.join(a.e2fsprogs, 'debugfs')
    names = run([debugfs, '-R', 'ls -p /boot', volume])
    for kind, out in (('vmlinuz', 'vmlinuz'), ('initrd.img', 'initrd')):
        hit = re.search(rf'/({re.escape(kind)}-[^/]+)/', names)
        if not hit:
            raise Failed(f'the image has no {kind} in /boot')
        run([debugfs, '-R',
             f'dump /boot/{hit.group(1)} {os.path.join(work, out)}', volume])
    os.remove(volume)
    a.payload = os.path.join(work, 'payload')
    shutil.copytree(INSTALL, a.payload)
    for name in ('mbr.bin', 'stage2.bin', 'BOOTX64.EFI', 'BOOTAA64.EFI'):
        shutil.copy(os.path.join(a.build, name), a.payload)


def run_case(a: argparse.Namespace, work: str, name: str) -> bool:
    try:
        CASES[name](Machine(a, work, name))
    except (Failed, OSError, subprocess.SubprocessError) as e:
        print(f'FAIL install {name}: {e}', flush=True)
        return False
    print(f'ok   install {name}', flush=True)
    return True


def main() -> int:
    a = parse_args()
    work = tempfile.mkdtemp(prefix='kam-install-')
    try:
        prepare(a, work)
        with ThreadPoolExecutor(max_workers=4) as pool:
            good = list(pool.map(lambda n: run_case(a, work, n), a.case))
    except Failed as e:
        print(f'FAIL install: {e}')
        good = [False]
    if all(good):
        shutil.rmtree(work)
        return 0
    print(f'the logs are in {work}')
    return 1


if __name__ == '__main__':
    sys.exit(main())

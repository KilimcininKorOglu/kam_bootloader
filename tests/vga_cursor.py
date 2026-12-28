#!/usr/bin/env python3
"""vga_cursor.py: boot QEMU into the BIOS menu and ask the VGA card where its
cursor is. The menu has none, so it must be outside of the 80x25 text page.
Usage: vga_cursor.py LOG SECS -- qemu... [args...]
"""
import os
import subprocess
import sys
import time
from typing import List

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from shot_boot import qmp  # noqa: E402  pylint: disable=C0413

CELLS = 80 * 25


def monitor(sock: str, line: str) -> str:
    resp = qmp(sock, {'execute': 'human-monitor-command',
                      'arguments': {'command-line': line}})
    return str(resp['return'])


def crt_register(sock: str, index: int) -> int:
    monitor(sock, f'o /b 0x3d4 {index:#x}')
    return int(monitor(sock, 'i /b 0x3d5').split('=')[1], 16)


def cursor_cell(qemu: List[str], log: str, secs: float) -> int:
    sock = log + '.qmp'
    if os.path.exists(sock):
        os.unlink(sock)
    with open(log, 'wb') as out:
        proc = subprocess.Popen(
            qemu + ['-qmp', f'unix:{sock},server=on,wait=off'],
            stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT)
        try:
            time.sleep(secs)
            return crt_register(sock, 0x0E) << 8 | crt_register(sock, 0x0F)
        finally:
            proc.kill()
            proc.wait()


def main() -> int:
    log, secs = sys.argv[1:3]
    cell = cursor_cell(sys.argv[4:], log, float(secs))
    with open(log, 'rb') as f:
        menu = b'Booting ' in f.read()
    if not menu or cell < CELLS:
        print(f'FAIL: menu shown: {menu}, cursor in cell {cell}')
        return 1
    print('PASS: no cursor in the menu')
    return 0


if __name__ == '__main__':
    sys.exit(main())

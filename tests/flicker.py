#!/usr/bin/env python3
"""flicker.py: the menu must never show anything but the finished picture.
Presses keys in the menu and takes screenshots all the time in between. A
single picture with another color, or without the menu, is a flicker.
Usage: flicker.py LOG SHOT_AT FRAMES COLOR... -- qemu... [args...]
Colors are RRGGBB, the first one is the background.
"""
import json
import os
import socket
import subprocess
import sys
import time
from typing import IO, Any, Dict, List

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from shot_boot import read_ppm  # noqa: E402  pylint: disable=C0413

KEYS = ['down', 'down', 'e', 'x', 'left', 'esc', 'up']


class Qmp:
    """One connection for all commands: a new one each time is too slow."""

    def __init__(self, path: str) -> None:
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(20)
        self.sock.connect(path)
        self.file: IO[bytes] = self.sock.makefile('rwb')
        self.file.readline()
        self.run('qmp_capabilities')

    def run(self, name: str, **args: Any) -> Dict[str, Any]:
        self.file.write(json.dumps({'execute': name,
                                    'arguments': args}).encode() + b'\n')
        self.file.flush()
        while True:
            answer = json.loads(self.file.readline())
            if 'error' in answer:
                raise RuntimeError(f'{name}: {answer["error"]}')
            if 'return' in answer:
                return dict(answer)

    def close(self) -> None:
        self.file.close()
        self.sock.close()


def bad_frame(path: str, colors: List[bytes]) -> str:
    _, _, px = read_ppm(path)
    others = {px[i:i + 3] for i in range(0, len(px), 3)} - set(colors)
    if others:
        return 'other colors: ' + ' '.join(sorted(o.hex() for o in others)[:4])
    if px.count(colors[0]) < len(px) // 6:
        return 'the background is missing'
    return ''


def watch(q: Qmp, ppm: str, frames: int, colors: List[bytes]) -> List[str]:
    faults = []
    for i in range(frames):
        if i % 5 == 0:
            q.run('send-key', keys=[{'type': 'qcode',
                                     'data': KEYS[i // 5 % len(KEYS)]}])
        q.run('screendump', filename=ppm, format='ppm')
        fault = bad_frame(ppm, colors)
        if fault:
            faults.append(f'frame {i}: {fault}')
    return faults


def main() -> int:
    split = sys.argv.index('--')
    log, shot_at, frames = sys.argv[1:4]
    colors = [bytes.fromhex(c) for c in sys.argv[4:split]]
    sock = log + '.qmp'
    if os.path.exists(sock):
        os.unlink(sock)
    with open(log, 'wb') as out:
        proc = subprocess.Popen(
            sys.argv[split + 1:] + ['-qmp', f'unix:{sock},server=on,wait=off'],
            stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT)
        try:
            time.sleep(float(shot_at))
            q = Qmp(sock)
            faults = watch(q, log + '.ppm', int(frames), colors)
            q.close()
        finally:
            proc.kill()
            proc.wait()
    for f in faults[:5]:
        print('FAIL:', f)
    if not faults:
        print(f'PASS: {frames} pictures without a flicker')
    return 1 if faults else 0


if __name__ == '__main__':
    sys.exit(main())

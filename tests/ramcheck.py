#!/usr/bin/env python3
"""ramcheck.py: look for secrets in the memory of a guest that ran with a
file as its RAM.
Usage: ramcheck.py RAM has|lacks [NAME=FILE | NAME=text:TEXT | NAME=keys:TEXT]...
keys: the way a PC keeps typed keys, each character with a scan code.
"""
import mmap
import re
import sys


def secret(value: str) -> bytes:
    """A pattern for what the memory is searched for."""
    if value.startswith('text:'):
        return re.escape(value[5:].encode())
    if value.startswith('keys:'):
        return b'.'.join(re.escape(c.encode()) for c in value[5:])
    with open(value, 'rb') as f:
        data = f.read()
    if len(data) < 16:
        raise SystemExit(f'ramcheck: {value} is too short to look for')
    return re.escape(data)


def main() -> int:
    ram, want, *names = sys.argv[1:]
    if want not in ('has', 'lacks') or not names:
        raise SystemExit(__doc__)
    bad = 0
    with open(ram, 'rb') as f, \
            mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as memory:
        for arg in names:
            name, value = arg.split('=', 1)
            hit = re.search(secret(value), memory, re.DOTALL)
            if bool(hit) != (want == 'has'):
                bad = 1
                where = f'at {hit.start():#x}' if hit else 'nowhere'
                print(f'FAIL: {name} is {where} in {ram}')
    if not bad:
        print(f'PASS: {ram} {want} ' + ', '.join(n.split('=')[0]
                                                 for n in names))
    return bad


if __name__ == '__main__':
    sys.exit(main())

#!/usr/bin/env python3
"""licenses.py: write THIRD_PARTY_LICENSES.txt, the licence texts of the foreign
code in a release. Every directory of third_party with C files is a component,
--add names one that comes from elsewhere. A component without a version or a
licence text stops the build.
Usage: licenses.py --out FILE --third-party DIR [--add NAME VERSION FILE]...
"""
import argparse
import os
import re
import sys
from typing import List, NamedTuple

RULE = '=' * 78


class Component(NamedTuple):
    name: str
    version: str
    texts: List[str]


def read_text(path: str) -> str:
    if not os.path.isfile(path):
        raise SystemExit(f'licenses: {path} is missing')
    with open(path, encoding='utf-8') as f:
        text = f.read().strip()
    if not text:
        raise SystemExit(f'licenses: {path} is empty')
    return text


def version_of(name: str, header: str) -> str:
    """From #define NAME_VERSION "1.2" or the NAME_VERSION_MAJOR family."""
    macro = rf'#define\s+{name.upper()}_VERSION'
    whole = re.search(macro + r'\s+"([^"]+)"', header)
    if whole:
        return whole.group(1)
    parts = [re.search(rf'{macro}_{part}\s+(\d+)', header)
             for part in ('MAJOR', 'MINOR', 'RELEASE')]
    if not all(parts):
        raise SystemExit(f'licenses: {name}.h does not name its version')
    return '.'.join(p.group(1) for p in parts if p)


def vendored(root: str) -> List[Component]:
    found = []
    for name in sorted(os.listdir(root)):
        where = os.path.join(root, name)
        if not os.path.isdir(where) or \
                not any(f.endswith('.c') for f in os.listdir(where)):
            continue
        texts = [read_text(os.path.join(where, 'LICENSE'))]
        if os.path.exists(os.path.join(where, 'NOTICE')):
            texts.append(read_text(os.path.join(where, 'NOTICE')))
        header = read_text(os.path.join(where, name + '.h'))
        found.append(Component(name, version_of(name, header), texts))
    if not found:
        raise SystemExit(f'licenses: no component in {root}')
    return found


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', required=True)
    ap.add_argument('--third-party', required=True)
    ap.add_argument('--add', nargs=3, action='append', default=[])
    a = ap.parse_args()
    parts = vendored(a.third_party)
    parts += [Component(n, v, [read_text(path)]) for n, v, path in a.add]
    blocks = ['Licences of the third-party code in KAM Bootloader.\n']
    blocks += [f'{RULE}\n{c.name} {c.version}\n{RULE}\n\n' +
               '\n\n'.join(c.texts) + '\n' for c in parts]
    with open(a.out, 'w', encoding='utf-8') as f:
        f.write('\n'.join(blocks))
    print(f'licenses: {a.out} ({", ".join(c.name for c in parts)})')
    return 0


if __name__ == '__main__':
    sys.exit(main())

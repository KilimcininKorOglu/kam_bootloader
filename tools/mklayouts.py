#!/usr/bin/env python3
"""mklayouts.py: write the keyboard layouts of the passphrase prompt. The
characters come from xkeyboard-config, through libxkbcommon, so this runs on
a Linux system that has both. Only needed for a new layout or version.
Usage: mklayouts.py VERSION-OF-XKEYBOARD-CONFIG > layouts.c
"""
import ctypes as C
import ctypes.util
import sys
import unicodedata
from typing import Dict, List, NamedTuple, Tuple


class Layout(NamedTuple):
    name: str     # in KAM.INI
    title: str    # on the screen
    layout: str   # in xkeyboard-config
    variant: str


LAYOUTS = [
    Layout('us', 'US', 'us', ''),
    Layout('trq', 'Turkish Q', 'tr', ''),
    Layout('trf', 'Turkish F', 'tr', 'f'),
    Layout('uk', 'UK', 'gb', ''),
    Layout('de', 'German', 'de', ''),
    Layout('de-nodeadkeys', 'German, no dead keys', 'de', 'nodeadkeys'),
    Layout('fr', 'French', 'fr', ''),
    Layout('fr-nodeadkeys', 'French, no dead keys', 'fr', 'nodeadkeys'),
    Layout('es', 'Spanish', 'es', ''),
    Layout('es-nodeadkeys', 'Spanish, no dead keys', 'es', 'nodeadkeys'),
]
# Key codes of Linux, which are the scan codes of a PC.
KEYS = [41, *range(2, 14), *range(16, 28), *range(30, 41), 43,
        *range(44, 54), 86]
# Dead keys: name, combining character, and what a space makes of it.
DEAD = [('grave', 0x300, '`'), ('acute', 0x301, "'"),
        ('circumflex', 0x302, '^'), ('tilde', 0x303, '~'),
        ('diaeresis', 0x308, '"'), ('cedilla', 0x327, '\u00b8')]
TWICE = {'acute': '\u00b4', 'diaeresis': '\u00a8'}
DEAD_BASE = 0xF8F0  # private use characters
LETTERS = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz'


class Names(C.Structure):
    _fields_ = [(n, C.c_char_p) for n in
                ('rules', 'model', 'layout', 'variant', 'options')]


def load() -> C.CDLL:
    lib = C.CDLL(ctypes.util.find_library('xkbcommon') or
                 'libxkbcommon.so.0')
    for name in ('xkb_context_new', 'xkb_keymap_new_from_names',
                 'xkb_state_new'):
        getattr(lib, name).restype = C.c_void_p
    lib.xkb_state_key_get_utf32.restype = C.c_uint32
    lib.xkb_state_key_get_one_sym.restype = C.c_uint32
    lib.xkb_keymap_mod_get_index.restype = C.c_uint32
    return lib


class Keyboard:
    def __init__(self, lib: C.CDLL, context: int, layout: Layout) -> None:
        names = Names(b'evdev', b'pc105', layout.layout.encode(),
                      layout.variant.encode(), b'')
        self.lib = lib
        self.map = C.c_void_p(lib.xkb_keymap_new_from_names(
            C.c_void_p(context), C.byref(names), 0))
        if not self.map:
            raise SystemExit(f'mklayouts: no layout {layout.name}')
        self.state = C.c_void_p(lib.xkb_state_new(self.map))
        self.mods = [1 << lib.xkb_keymap_mod_get_index(self.map, m)
                     for m in (b'Shift', b'Mod5', b'Lock')]

    def char(self, key: int, level: int, caps: bool) -> int:
        """level: 1 = Shift, 2 = AltGr"""
        shift, altgr, lock = self.mods
        held = (shift if level & 1 else 0) | (altgr if level & 2 else 0)
        self.lib.xkb_state_update_mask(self.state, held, 0,
                                       lock if caps else 0, 0, 0, 0)
        symbol = self.lib.xkb_state_key_get_one_sym(self.state, key + 8)
        name = C.create_string_buffer(64)
        self.lib.xkb_keysym_get_name(symbol, name, 64)
        for i, (dead, _, _) in enumerate(DEAD):
            if name.value.decode() == 'dead_' + dead:
                return DEAD_BASE + i
        code = self.lib.xkb_state_key_get_utf32(self.state, key + 8)
        return code if 0x20 <= code < DEAD_BASE else 0


def key_row(board: Keyboard, key: int) -> Tuple[List[int], int]:
    """The characters of the four levels, and for each half whether Caps
    Lock works as Shift."""
    row = [board.char(key, level, False) for level in range(4)]
    caps = 0
    for level in range(4):
        with_caps = board.char(key, level, True)
        if with_caps == row[level]:
            continue
        # A key without a capital letter on Shift stays as it is.
        if with_caps == row[level ^ 1]:
            caps |= 1 << (level >> 1)
    return row, caps


def joined() -> List[Tuple[int, int, int]]:
    out = []
    for i, (name, mark, space) in enumerate(DEAD):
        out.append((DEAD_BASE + i, 0x20, ord(space)))
        out.append((DEAD_BASE + i, DEAD_BASE + i,
                    ord(TWICE.get(name, space))))
        for letter in LETTERS:
            text = unicodedata.normalize('NFC', letter + chr(mark))
            if len(text) == 1:
                out.append((DEAD_BASE + i, ord(letter), ord(text)))
    return out


def write_rows(rows: Dict[str, List[Tuple[List[int], int]]]) -> None:
    print('const unsigned short kam_layout_chars[][KAM_LAYOUT_KEYS][4] = {')
    for layout in LAYOUTS:
        print(f'    {{ /* {layout.name} */')
        for i, (row, _) in enumerate(rows[layout.name]):
            values = ', '.join(f'0x{v:04X}' for v in row)
            print(f'        {{{values}}}, /* key {KEYS[i]} */')
        print('    },')
    print('};\n')
    print('const unsigned char kam_layout_caps[][KAM_LAYOUT_KEYS] = {')
    for layout in LAYOUTS:
        print('    {' + ', '.join(str(c) for _, c in rows[layout.name]) + '},')
    print('};\n')


def main() -> int:
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    lib = load()
    context = lib.xkb_context_new(0)
    rows = {}
    for layout in LAYOUTS:
        board = Keyboard(lib, context, layout)
        rows[layout.name] = [key_row(board, key) for key in KEYS]
    print(f'/* Keyboard layouts of xkeyboard-config {sys.argv[1]}. '
          'Made by tools/mklayouts.py, do not\n * edit. The licence is in '
          'the file LICENSE. */\n')
    print('#include "layouts.h"\n')
    print('const char *const kam_layout_names[][2] = {')
    for layout in LAYOUTS:
        print(f'    {{"{layout.name}", "{layout.title}"}},')
    print('};\n')
    print('const unsigned kam_layout_count = '
          'sizeof(kam_layout_names) / sizeof(kam_layout_names[0]);\n')
    print('const unsigned char kam_layout_codes[KAM_LAYOUT_KEYS] = {')
    print('    ' + ', '.join(str(k) for k in KEYS) + '};\n')
    write_rows(rows)
    pairs = joined()
    print('const unsigned short kam_layout_joined[][3] = {')
    for dead, base, result in pairs:
        print(f'    {{0x{dead:04X}, 0x{base:04X}, 0x{result:04X}}},')
    print('};\n')
    print('const unsigned kam_layout_joins = '
          'sizeof(kam_layout_joined) / sizeof(kam_layout_joined[0]);')
    return 0


if __name__ == '__main__':
    sys.exit(main())

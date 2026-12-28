#!/usr/bin/env python3
"""shot_menu.py: boot QEMU, take a picture of the menu and count its colors.
Usage: shot_menu.py LOG SHOT_AT BACK TEXT SEL_BACK SEL_TEXT [LOGO WxH]
           -- qemu... [args...]
Colors are RRGGBB. No pixel may have another color. LOGO is the color of a
logo that is one box of WxH pixels in the middle of a row.
"""
import collections
import os
import sys
from typing import Dict, List, Tuple

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
from shot_boot import capture, read_ppm  # noqa: E402  pylint: disable=C0413

MIN_TEXT = 200  # pixels of the letters
MIN_BAR = 400 * 14  # of the selected row


def count_colors(px: bytes) -> Dict[str, int]:
    found = collections.Counter(px[i:i + 3] for i in range(0, len(px), 3))
    return {k.hex(): v for k, v in found.items()}


def logo_place(w: int, px: bytes, color: str) -> Tuple[int, int, int, int]:
    """Left, top, width and height of the pixels with this color."""
    want = bytes.fromhex(color)
    spots = [i // 3 for i in range(0, len(px), 3) if px[i:i + 3] == want]
    xs = [s % w for s in spots]
    ys = [s // w for s in spots]
    return min(xs), min(ys), max(xs) - min(xs) + 1, max(ys) - min(ys) + 1


def check(w: int, px: bytes, colors: List[str], logo: List[str]) -> List[str]:
    found = count_colors(px)
    faults = []
    back, text, sel_back, sel_text = colors
    least = {back: len(px) // 3 // 2, text: MIN_TEXT, sel_back: MIN_BAR,
             sel_text: MIN_TEXT // 4}
    for color, n in least.items():
        if found.get(color, 0) < n:
            faults.append(f'{color}: {found.get(color, 0)} pixels, want {n}')
    others = set(found) - set(colors) - set(logo[:1])
    if others:
        faults.append(f'other colors: {sorted(others)[:5]}')
    if logo:
        lw, lh = map(int, logo[1].split('x'))
        if found.get(logo[0], 0) != lw * lh:
            faults.append(f'logo: {found.get(logo[0], 0)} pixels')
        else:
            place = logo_place(w, px, logo[0])
            if place[2:] != (lw, lh) or place[0] != (w - lw) // 2:
                faults.append(f'logo at {place}')
    return faults


def main() -> int:
    split = sys.argv.index('--')
    log, shot_at = sys.argv[1:3]
    colors, logo = sys.argv[3:7], sys.argv[7:split]
    ppm = capture(sys.argv[split + 1:], log, float(shot_at))
    w, h, px = read_ppm(ppm)
    faults = check(w, px, colors, logo)
    for f in faults:
        print(f'FAIL: {f} ({w}x{h}, {ppm})')
    if not faults:
        print(f'PASS: menu colors on {w}x{h}')
    return 1 if faults else 0


if __name__ == '__main__':
    sys.exit(main())

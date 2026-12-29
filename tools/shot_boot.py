#!/usr/bin/env python3
"""shot_boot.py: boot QEMU, screenshot the display over QMP, and assert the
KAM GOP header pixels. The framebuffer persists after ExitBootServices, so
the shot is taken when the kernel reports, or after SECS.
Usage: shot_boot.py LOG SECS -- qemu... [args...]
Asserts: (5,5) orange header, (w-5,h-5) dark background, (25,80) white bar,
(0,0) white frame, and no pixel in any other color. Resolution comes from the serial log 'GOP WxH' line.
"""
import json
import os
import re
import socket
import subprocess
import sys
import time
from typing import Any, Dict, List, Tuple

# Must match the constants and geometry in src/uefi/gop.c.
ORANGE = (0xB4, 0x5A, 0x00)
BG = (0x0A, 0x14, 0x1E)
WHITE = (0xFF, 0xFF, 0xFF)
KERNEL_OK = b"KAM-KERNEL-OK"  # the kernel starts after the header is drawn


def qmp(sock_path: str, cmd: Dict[str, Any],
        timeout: float = 20) -> Dict[str, Any]:
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(timeout)
    s.connect(sock_path)
    f = s.makefile("rwb")
    f.readline()  # greeting
    f.write(json.dumps({"execute": "qmp_capabilities"}).encode() + b"\n")
    f.flush()
    f.readline()  # ack
    f.write(json.dumps(cmd).encode() + b"\n")
    f.flush()
    resp = json.loads(f.readline().decode())
    f.close()
    s.close()
    return resp


def read_ppm(path: str) -> Tuple[int, int, bytes]:
    with open(path, "rb") as f:
        assert f.readline().strip() == b"P6"
        dims = f.readline().split()
        while dims[0].startswith(b"#"):
            dims = f.readline().split()
        w, h = int(dims[0]), int(dims[1])
        maxv = f.readline().split()
        assert int(maxv[0]) == 255
        px = f.read(w * h * 3)
    assert len(px) == w * h * 3
    return w, h, px


def wait_for(log: str, marker: bytes, secs: float) -> None:
    """Return when marker is in the log, or after secs. No marker: secs."""
    end = time.time() + secs
    while time.time() < end:
        time.sleep(0.2)
        with open(log, "rb") as f:
            if marker and marker in f.read():
                return


def capture(qemu: List[str], log: str, secs: float,
            marker: bytes = b"") -> str:
    """Run QEMU, take a screenshot when marker is in the log or after secs,
    return its path."""
    sock = log + ".qmp"
    ppm = log + ".ppm"
    for p in (sock, ppm):
        try:
            os.unlink(p)
        except OSError:
            pass

    out = open(log, "wb")
    proc = subprocess.Popen(qemu + ["-qmp", f"unix:{sock},server=on,wait=off"],
                            stdin=subprocess.DEVNULL, stdout=out,
                            stderr=subprocess.STDOUT)
    try:
        wait_for(log, marker, secs)
        resp = qmp(sock, {"execute": "screendump",
                          "arguments": {"filename": ppm, "format": "ppm"}})
        assert "return" in resp, resp
        time.sleep(2)
    finally:
        proc.kill()
        proc.wait()
    out.close()
    return ppm


def art_ok(w: int, h: int, px: bytes) -> bool:
    """Compare the picture with the art, print what differs."""
    def at(x: int, y: int) -> Tuple[int, int, int]:
        o = (y * w + x) * 3
        return (px[o], px[o + 1], px[o + 2])

    checks = [("header", (5, 5), ORANGE), ("background", (w - 5, h - 5), BG),
              ("bar", (25, 80), WHITE), ("frame", (0, 0), WHITE)]
    ok = True
    for name, (x, y), want in checks:
        got = at(x, y)
        status = "ok" if got == want else "MISMATCH"
        if got != want:
            ok = False
        print(f"{name} ({x},{y}): got {got} want {want} {status}")
    art = {bytes(c) for c in (ORANGE, BG, WHITE)}
    foreign = sum(px[i:i + 3] not in art for i in range(0, len(px), 3))
    if foreign:
        ok = False
        print(f"{foreign} pixels are not part of the art (console text?)")
    return ok


def main() -> int:
    log, secs = sys.argv[1:3]
    assert sys.argv[3] == "--"
    ppm = capture(sys.argv[4:], log, float(secs), KERNEL_OK)
    with open(log, "rb") as f:
        data = f.read().replace(b"\0", b"")
    m = re.search(rb"GOP (\d+)x(\d+)", data)
    if not m:
        print("FAIL: no GOP mode line (fallback text mode?)")
        return 1
    w, h = int(m.group(1)), int(m.group(2))
    pw, ph, px = read_ppm(ppm)
    assert (pw, ph) == (w, h), ((pw, ph), (w, h))
    ok = art_ok(w, h, px)
    print("PASS: GOP header pixels verified" if ok else "FAIL: pixel mismatch")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())

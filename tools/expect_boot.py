#!/usr/bin/env python3
"""expect_boot.py: run QEMU and walk through screens. Wait for the text of a
step in the serial output, send its keys, go on with the next step. Each
step only looks at output that came after the step before.
Usage: expect_boot.py LOG SECS [TEXT KEYS]... LAST_TEXT -- qemu... [args...]
SECS is the limit of the whole run. In KEYS, \\r is Enter, \\b is Backspace,
\\e is Esc, and \\u, \\d, \\<, \\> are the arrows up, down, left, right.
All of these go through the serial line. \\[alt_r+q] presses keys of the
keyboard, by the names that QEMU gives to the keys of a US keyboard.
"""
import json
import os
import re
import socket
import subprocess
import sys
import time
from typing import Any, List, Tuple

SETTLE = 1.0  # a screen drops keys that arrive while it draws
KEY_GAP = 0.3


KEYS = {"\\r": b"\r", "\\d": b"\x1b[B", "\\u": b"\x1b[A", "\\<": b"\x1b[D",
        "\\>": b"\x1b[C", "\\b": b"\x08", "\\e": b"\x1b"}


def keys_of(text: str) -> List[bytes]:
    parts = re.findall(r"\\\[[^]]+\]|\\.|.", text)
    return [KEYS.get(p) or p.encode("ascii") for p in parts]


def monitor(log: str) -> str:
    """The control socket. Its path is short, because the system limits it."""
    return f"/tmp/kam-{os.getpid()}-{os.path.basename(log)[:40]}.qmp"


def press(path: str, names: List[str]) -> None:
    """Hold the keys down in this order, then let them go."""
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
        s.settimeout(20)
        s.connect(path)
        with s.makefile("rwb") as f:
            f.readline()  # greeting
            ask(f, "qmp_capabilities", {})
            for down, order in ((True, names), (False, names[::-1])):
                for name in order:
                    key = {"type": "qcode", "data": name}
                    ask(f, "input-send-event", {"events": [
                        {"type": "key", "data": {"down": down, "key": key}}]})
                    time.sleep(0.05)


def ask(f: Any, command: str, arguments: Any) -> None:
    f.write(json.dumps({"execute": command,
                        "arguments": arguments}).encode() + b"\n")
    f.flush()
    answer = json.loads(f.readline())
    while "event" in answer:
        answer = json.loads(f.readline())
    if "error" in answer:
        raise SystemExit(f"expect_boot: {answer['error']}")


def wait_for(proc: 'subprocess.Popen[bytes]', log: str, text: bytes, at: int,
             end: float) -> int:
    """Offset after text, or -1 when it does not come."""
    while time.time() < end:
        with open(log, "rb") as f:
            pos = f.read().find(text, at)
        if pos >= 0:
            return pos + len(text)
        if proc.poll() is not None:
            break
        time.sleep(0.2)
    return -1


def send(proc: 'subprocess.Popen[bytes]', keys: List[bytes],
         log: str) -> None:
    assert proc.stdin is not None
    time.sleep(SETTLE)
    for k in keys:
        if k.startswith(b"\\["):
            press(monitor(log), k[2:-1].decode("ascii").split("+"))
        else:
            proc.stdin.write(k)
            proc.stdin.flush()
        time.sleep(KEY_GAP)


def walk(proc: 'subprocess.Popen[bytes]', log: str,
         steps: List[Tuple[str, str]], end: float) -> str:
    """Text of the first step that did not come, or an empty string."""
    at = 0
    for text, keys in steps:
        at = wait_for(proc, log, text.encode("ascii"), at, end)
        if at < 0:
            return text
        if keys:
            send(proc, keys_of(keys), log)
    return ""


def main() -> int:
    split = sys.argv.index("--")
    log, secs, *script = sys.argv[1:split]
    assert len(script) % 2 == 1, "the last step has no keys"
    steps = list(zip(script[0::2], script[1::2] + [""]))
    qemu = sys.argv[split + 1:]
    keyboard = any("\\[" in keys for _, keys in steps)
    if keyboard:
        qemu += ["-qmp", f"unix:{monitor(log)},server=on,wait=off"]
    with open(log, "wb") as out:
        proc = subprocess.Popen(qemu, stdin=subprocess.PIPE,
                                stdout=out, stderr=subprocess.STDOUT)
        try:
            missing = walk(proc, log, steps, time.time() + int(secs))
            time.sleep(SETTLE)  # let the guest finish its disk writes
        finally:
            proc.kill()
            proc.wait()
            if keyboard and os.path.exists(monitor(log)):
                os.unlink(monitor(log))
    if not missing:
        print(f"PASS: '{steps[-1][0]}' found in {log}")
        return 0
    print(f"FAIL: '{missing}' missing in {log}")
    with open(log, "rb") as f:
        print(f.read().replace(b"\0", b"")[-1500:].decode("utf-8", "replace"))
    return 1


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""drive_boot.py: run QEMU, hold menu keys on the serial console, and pass
only if EXPECT appears. The firmware auto-boots our partitioned ESP
(Boot0001), so no shell driving is needed: keys go out from t=1s, paced
0.5s, covering the whole menu window. Digits beyond the entry count and
keys outside the menu are ignored by the app. QEMU stops shortly after
EXPECT appears, or after SECS.
Usage: drive_boot.py LOG SECS EXPECT KEYS KEYSECS -- qemu... [args...]
KEYS empty = let the menu time out (default entry).
"""
import subprocess
import sys
import threading
import time
from typing import IO, List

GRACE = 1.0  # let the guest finish its line and its disk writes


def feed(stdin: IO[bytes], keys: bytes, keysecs: float) -> None:
    try:
        time.sleep(1)
        end = time.time() + keysecs
        while keys and time.time() < end:
            stdin.write(keys)
            stdin.flush()
            time.sleep(0.5)
    except (BrokenPipeError, ValueError):
        pass  # QEMU is gone: nothing left to type to


def read_log(log: str) -> bytes:
    with open(log, "rb") as f:
        return f.read()


def watch(proc: 'subprocess.Popen[bytes]', log: str, expect: bytes,
          secs: int) -> None:
    """Return when EXPECT is in the log, QEMU exits, or time is up."""
    end = time.time() + secs
    while time.time() < end and proc.poll() is None:
        if expect in read_log(log):
            time.sleep(GRACE)
            return
        time.sleep(0.2)


def run(qemu: List[str], log: str, expect: bytes, keys: bytes, secs: int,
        keysecs: float) -> bytes:
    with open(log, "wb") as out:
        proc = subprocess.Popen(qemu, stdin=subprocess.PIPE, stdout=out,
                                stderr=subprocess.STDOUT)
        try:
            assert proc.stdin is not None
            threading.Thread(target=feed, args=(proc.stdin, keys, keysecs),
                             daemon=True).start()
            watch(proc, log, expect, secs)
        finally:
            proc.kill()
            proc.wait()
    return read_log(log)


def main() -> int:
    log, secs, expect, keys, keysecs = sys.argv[1:6]
    assert sys.argv[6] == "--"
    # Backslash escapes in KEYS: \r = carriage return (submit).
    typed = keys.replace("\\r", "\r").encode("ascii")
    data = run(sys.argv[7:], log, expect.encode("ascii"), typed, int(secs),
               float(keysecs))
    if expect.encode("ascii") in data:
        print(f"PASS: '{expect}' found in {log}")
        return 0
    print(f"FAIL: '{expect}' missing in {log}")
    tail = data.replace(b"\0", b"")[-2000:].decode("utf-8", "replace")
    print("\n".join(tail.splitlines()[-12:]))
    return 1


if __name__ == "__main__":
    sys.exit(main())

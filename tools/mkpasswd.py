#!/usr/bin/env python3
"""mkpasswd.py: generate KAM.INI password lines.
Stores only a salted SHA-256 hash: the password itself is never written
anywhere, so it cannot be recovered from the config (one-way).
Usage: mkpasswd.py [--password kamboot] [--salt COST164] [--timeout 5]
Without --password it asks for one, so the password stays out of the shell
history. A password piped to stdin works too.
"""
import argparse
import getpass
import hashlib
import secrets
import sys

# The boot prompt takes these characters and this length, and KAM.INI holds
# a salt of the same size (KAM_PW_CHARS, KAM_SALT_CHARS, minus terminator).
MAX_CHARS = 63


def usable(text: str) -> bool:
    return 0 < len(text) <= MAX_CHARS and all(" " <= c <= "~" for c in text)


def ask_password() -> str:
    if not sys.stdin.isatty():
        return sys.stdin.readline().rstrip("\r\n")
    password = getpass.getpass("Password: ")
    if getpass.getpass("Again: ") != password:
        sys.exit("mkpasswd: the passwords differ")
    return password


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--password", default=None)
    ap.add_argument("--salt", default=None)
    ap.add_argument("--timeout", type=int, default=5)
    a = ap.parse_args()
    password = a.password if a.password is not None else ask_password()
    salt = a.salt if a.salt is not None else f"C{secrets.randbelow(1 << 63):016x}"
    if not usable(password):
        sys.exit("mkpasswd: the boot prompt takes 1 to 63 ASCII characters, "
                 "this password could never be typed there")
    # KAM.INI values lose the spaces around them.
    if not usable(salt) or salt != salt.strip():
        sys.exit("mkpasswd: the salt must be 1 to 63 ASCII characters "
                 "without spaces around it")
    digest = hashlib.sha256((salt + password).encode("ascii")).hexdigest()
    print(f"timeout {a.timeout}")
    print("default 1")
    print(f"password_salt {salt}")
    print(f"password_hash {digest}")


if __name__ == "__main__":
    main()

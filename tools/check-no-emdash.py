#!/usr/bin/env python3
"""Fails if a text file tracked by git contains the em-dash (U+2014) (I127).

The project bans the character everywhere (comments, docs, log strings). The
files come from `git ls-files`; if git is unavailable the check FAILS rather than
pass silently. Binary files (by extension, or a NUL byte in the first 8 KB) and
external/ are skipped. ALLOWED lists the known hits, each with a reason.

`--self-test` checks the text scanner on crafted bytes; it is its own ctest.
"""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EMDASH = "\u2014".encode("utf-8")
SKIP_PREFIXES = ("external/", ".codegraph/")
BINARY_SUFFIXES = {".png", ".jpg", ".jpeg", ".gif", ".ico", ".dylib", ".a", ".so", ".o",
                   ".ttf", ".otf", ".pdf", ".zip", ".gz", ".bin", ".webp", ".icns"}
# Tracked text files that may hold the character: path -> reason.
ALLOWED = {}
MIN_FILES = 200


def is_binary(rel, data):
    return Path(rel).suffix.lower() in BINARY_SUFFIXES or b"\0" in data[:8192]


def hits(data):
    """Line numbers holding an em-dash."""
    return [n for n, line in enumerate(data.split(b"\n"), 1) if EMDASH in line]


def self_test():
    cases = [
        ("em-dash", b"a \xe2\x80\x94 b\n", True),
        ("hyphen", b"a - b\n", False),
        ("en-dash", b"a \xe2\x80\x93 b\n", False),
    ]
    bad = 0
    for name, data, expect in cases:
        if bool(hits(data)) != expect:
            print(f"self-test FAILED: {name}")
            bad += 1
    if not is_binary("x.bin", b"abc") or not is_binary("x.txt", b"a\0b") or is_binary("x.md", b"abc"):
        print("self-test FAILED: binary detection")
        bad += 1
    print("no-emdash self-test: " + ("ok" if not bad else f"{bad} failure(s)"))
    return 1 if bad else 0


def main():
    if "--self-test" in sys.argv:
        return self_test()
    try:
        out = subprocess.run(["git", "ls-files", "-z"], cwd=ROOT, check=True,
                             capture_output=True).stdout
    except (OSError, subprocess.CalledProcessError) as error:
        print(f"no-emdash: cannot list tracked files with git ({error}): failing, not passing")
        return 1
    names = [n for n in out.decode("utf-8").split("\0") if n]
    problems = []
    checked = 0
    for rel in names:
        if rel.startswith(SKIP_PREFIXES) or rel in ALLOWED:
            continue
        path = ROOT / rel
        if not path.is_file():
            continue
        data = path.read_bytes()
        if is_binary(rel, data):
            continue
        checked += 1
        for number in hits(data):
            problems.append(f"{rel}:{number}: em-dash (U+2014); use a plain hyphen")
    if checked < MIN_FILES:
        problems.append(f"only {checked} text files checked (expected at least {MIN_FILES}): the check has lost its files")
    for p in problems:
        print(p)
    if problems:
        print(f"no-emdash: {len(problems)} problem(s)")
        return 1
    print(f"no-emdash: ok ({checked} text files)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""The library's symbol table (E2).

  --static PATH   libedge-lighting.a: no DEFINED glad symbol and no glad archive
                  member (undefined references to glad_gl* are expected: the
                  host supplies glad).
"""
import argparse
import re
import subprocess
import sys

GLAD = re.compile(r"glad|GLAD_|GLVersion", re.IGNORECASE)


def run(cmd):
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(f"{' '.join(cmd)} failed: {result.stderr.strip()}")
    return result.stdout.splitlines()


def apple():
    return sys.platform == "darwin"


def check_static(path):
    problems = []
    for member in run(["ar", "t", path]):
        if GLAD.search(member):
            problems.append(f"archive member: {member}")
    flags = ["-g", "--defined-only"] if not apple() else ["-gU"]
    for line in run(["nm", *flags, path]):
        parts = line.split()
        if len(parts) >= 2 and GLAD.search(parts[-1]) and len(parts) >= 3:
            problems.append(f"defines a glad symbol: {parts[-1]}")
    return problems


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--static", required=True)
    args = parser.parse_args()
    problems = check_static(args.static)
    print(f"{args.static}: checked for glad")
    for problem in problems[:40]:
        print(problem)
    if problems:
        print(f"{len(problems)} problem(s)", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

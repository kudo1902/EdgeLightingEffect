#!/usr/bin/env python3
"""The library's symbol tables (E2).

  --dylib PATH --count N   libedge-lighting-c: exactly N exported symbols, all
                           el_*; none of glad's (glad, GLAD_, GLVersion). On
                           Apple every UNDEFINED symbol must either come from a
                           named system library or be glad's: the dylib is
                           linked with -undefined dynamic_lookup, which would
                           otherwise let a stray unresolved reference through.
  --static PATH            libedge-lighting.a: no DEFINED glad symbol and no
                           glad archive member (undefined references to glad_gl*
                           are expected: the host supplies them).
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


def check_dylib(path, count):
    problems = []
    if apple():
        exported = [line.split()[-1] for line in run(["nm", "-gU", path])]
    else:
        exported = [line.split()[-1] for line in run(["nm", "-D", "--defined-only", path])]
    if len(exported) != count:
        problems.append(f"{len(exported)} exported symbols, expected {count}")
    prefix = "_el_" if apple() else "el_"
    for name in exported:
        if not name.startswith(prefix):
            problems.append(f"exported, not an el_* function: {name}")
        if GLAD.search(name):
            problems.append(f"exports a glad symbol: {name}")
    if apple():
        looked_up = re.compile(r"\(undefined\) external (\S+) \(dynamically looked up\)")
        for line in run(["nm", "-um", path]):
            match = looked_up.search(line)
            if match and not GLAD.search(match.group(1)):
                problems.append(f"undefined, bound by process-wide lookup and not glad's: {match.group(1)}")
    return exported, problems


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
    parser.add_argument("--dylib")
    parser.add_argument("--count", type=int)
    parser.add_argument("--static")
    args = parser.parse_args()
    problems = []
    if args.dylib:
        exported, found = check_dylib(args.dylib, args.count)
        problems += found
        print(f"{args.dylib}: {len(exported)} exported symbols")
    if args.static:
        problems += check_static(args.static)
        print(f"{args.static}: checked for glad")
    for problem in problems[:40]:
        print(problem)
    if problems:
        print(f"{len(problems)} problem(s)", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

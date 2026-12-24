#!/usr/bin/env python3
"""Fails if a layer other than the neon (and the debug annotations) reads the neon's config.

E1 of the architecture redesign: every outline a layer follows is a Shape
(Config::shapes), named by that layer's own id (DropletsConfig::followShape,
LensFlareConfig::followShape, SpotlightConfig::clipShape), so the droplets, the
lens flare and the spotlight never look at a neon rect. The debug layer is the
one named exception - it annotates a rect (its colour strip, stops and hue) and
so reads it - and is not checked here.

Every C++ source under lib/src and lib/internal is checked EXCEPT the files that
legitimately speak of the neon, listed in ALLOWED below with the reason for each.
Scanning everything (not three name prefixes) means a new file - a renderer, a
helper under util/ - is held to the rule by default, and a layer file renamed
off its prefix cannot slip out. Comments and string literals are ignored. A
source that mentions NeonRectConfig, NeonConfig, GetNeonRect*,
`.neon`, `::neon` (a member pointer such as `&Config::neon`) or `rects` in code
fails. lib/include is scanned with the rest.

`--self-test` runs the checker on a scratch file that reads `config.neon.rects`
(it must fail), one whose only mention is in a comment or a string (it must
pass), and one with a `//` inside a string literal followed by a violation (it
must fail); it is registered as its own ctest.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIRS = ["lib/src", "lib/internal", "lib/include"]
# Path prefixes (relative to the root) and the reason each may read neon config.
# Kept to files that actually need it: a prefix with no hit is removed, so a new
# mention anywhere else fails. (The debug header names no neon config in code.)
ALLOWED = [
    ("lib/src/renderer/neon/", "the neon layer itself"),
    ("lib/internal/renderer/neon/", "the neon layer itself, its tuning header included"),
    ("lib/src/renderer/debug/debug-renderer.cpp", "the one named exception: annotates a rect (strip, stops, hue)"),
    ("lib/src/config/config-", "the config's own field table, equality and sanitiser: they describe every field"),
    ("lib/src/core/edge-lighting-config.cpp", "the effect: stamps colour transitions per rect"),
    ("lib/src/core/edge-lighting.cpp", "the effect: counts drawn rects"),
    ("lib/src/animation/", "animations write the neon rect their target names"),
    ("lib/include/config/config.h", "Config holds the neon group and its rect accessors"),
    ("lib/include/config/config-neon.h", "defines NeonConfig and NeonRectConfig, the config's own types"),
]
# The public root (lib/include) is scanned too: it names the neon in comments
# and documentation only, which this check ignores, so config.h and
# config-neon.h are the entries it needs. The animation headers and config-fields.h speak of "neon.rects" in
# comments.
# `config.neon`, `.neon.`, `neon.rects`: the neon group as a member access.
FORBIDDEN = re.compile(
    r"\b(GetNeonRect\w*|GetDrawnNeonRectCount|IsAnyNeonEnabled|NeonRectConfig|NeonConfig)\b"
    r"|\.neon\b|\bneon\.|\brects\b|::neon\b"
)


# A comment or a string/char literal, whichever comes first, so a `//` inside a
# string does not start a comment and a quote inside a comment does not start a
# string. Raw strings (the embedded shaders) are not in these directories.
TOKEN = re.compile(
    r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'""",
    re.S,
)


def strip_comments(text):
    """Blank comments and the CONTENT of string literals, keeping newlines."""

    def blank(match):
        token = match.group(0)
        if token.startswith(("//", "/*")):
            return "\n" * token.count("\n")
        return token[0] + token[-1]

    return TOKEN.sub(blank, text)


def violations(code):
    for number, line in enumerate(code.split("\n"), 1):
        if FORBIDDEN.search(line):
            yield number, line.strip()


def is_allowed(rel):
    return any(rel.startswith(prefix) for prefix, _ in ALLOWED)


def self_test():
    cases = [
        ("reads config.neon.rects", "int f(Config& c) { return c.neon.rects.size(); }\n", True),
        ("names NeonRectConfig", "void g(const NeonRectConfig& r);\n", True),
        ("comment and string only", '// config.neon.rects\nconst char* s = "neon.rects";\n', False),
        ("// inside a string then a violation", 'const char* u = "http://x"; auto n = c.neon.rects;\n', True),
        ("block comment", "/* NeonConfig */ int x;\n", False),
        ("member pointer", "auto p = &Config::neon;\n", True),
        ("member pointer to a rect list", "auto p = &NeonConfig::rects;\n", True),
        ("::neon in a comment", "// &Config::neon\nint x;\n", False),
    ]
    bad = 0
    for name, text, expect_fail in cases:
        failed = any(True for _ in violations(strip_comments(text)))
        if failed != expect_fail:
            print(f"self-test FAILED: {name}: expected {'a violation' if expect_fail else 'none'}")
            bad += 1
    # The allow-list: the public root is held, config.h alone is let through.
    for rel, expect in (
        ("lib/include/config/config.h", True),
        ("lib/include/animation/animation.h", False),
        ("lib/include/config/config-fields.h", False),
    ):
        if is_allowed(rel) != expect:
            print(f"self-test FAILED: is_allowed({rel}) is not {expect}")
            bad += 1
    if "lib/include" not in DIRS:
        print("self-test FAILED: lib/include is not scanned")
        bad += 1
    print("neon-isolation self-test: " + ("ok" if not bad else f"{bad} failure(s)"))
    return 1 if bad else 0


def main():
    if "--self-test" in sys.argv:
        return self_test()
    problems = []
    checked = 0
    for d in DIRS:
        for path in sorted((ROOT / d).rglob("*")):
            if path.suffix not in (".h", ".cpp"):
                continue
            rel = path.relative_to(ROOT).as_posix()
            if is_allowed(rel):
                continue
            checked += 1
            code = strip_comments(path.read_text(encoding="utf-8"))
            for number, line in violations(code):
                problems.append(f"{rel}:{number}: reads neon config: {line}")
    if checked < 25:
        problems.append(f"only {checked} sources found: the check has lost its files")
    for p in problems:
        print(p)
    if problems:
        print(f"neon-isolation: {len(problems)} problem(s)")
        return 1
    print(f"neon-isolation: ok ({checked} sources)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

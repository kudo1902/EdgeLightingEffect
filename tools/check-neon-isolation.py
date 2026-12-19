#!/usr/bin/env python3
"""Fails if a layer other than the neon (and the debug annotations) reads the neon's config.

E1 of the architecture redesign: every outline a layer follows is a Shape
(Config::shapes), named by that layer's own id (DropletsConfig::followShape,
LensFlareConfig::followShape, SpotlightConfig::clipShape), so the droplets, the
lens flare and the spotlight never look at a neon rect. The debug layer is the
one named exception - it annotates a rect (its colour strip, stops and hue) and
so reads it - and is not checked here.

A layer is checked by its file names: every source under lib/src/renderer and
lib/internal/renderer whose name starts with droplets, lens-flare or spotlight.
Comments are ignored. A source of one of them that mentions NeonRectConfig,
NeonConfig, GetNeonRect*, GetPrimaryRect*, `.neon` or `rects` in code fails.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIRS = ["lib/src/renderer", "lib/internal/renderer"]
PREFIXES = ("droplets", "lens-flare", "spotlight")
# `config.neon`, `.neon.`, `neon.rects`: the neon group as a member access.
FORBIDDEN = re.compile(
    r"\b(GetNeonRect\w*|GetPrimaryRect\w*|GetDrawnNeonRectCount|IsAnyNeonEnabled|NeonRectConfig|NeonConfig)\b"
    r"|\.neon\b|\bneon\.|\brects\b"
)


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def main():
    problems = []
    checked = 0
    for d in DIRS:
        for path in sorted((ROOT / d).iterdir()):
            if path.suffix not in (".h", ".cpp") or not path.name.startswith(PREFIXES):
                continue
            checked += 1
            code = strip_comments(path.read_text(encoding="utf-8"))
            for number, line in enumerate(code.split("\n"), 1):
                if FORBIDDEN.search(line):
                    problems.append(f"{path.relative_to(ROOT)}:{number}: reads neon config: {line.strip()}")
    if checked < 6:
        problems.append(f"only {checked} layer sources found: the check has lost its files")
    for p in problems:
        print(p)
    if problems:
        print(f"neon-isolation: {len(problems)} problem(s)")
        return 1
    print(f"neon-isolation: ok ({checked} sources)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

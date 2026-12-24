#!/usr/bin/env python3
"""Fails if the effect's core names a concrete renderer.

Core is the effect (core/), the configuration (config/) and the shared
buffers (buffer/), in lib/src, lib/include and lib/internal. Adding a built-in
layer must touch none of it but config/ (a new sub-config), and config/ too
names no renderer: the effect asks RendererRegistry for a
renderer by id, and the one file that names the classes is
lib/src/renderer/builtin-renderers.cpp. So core may include only the renderer
interface headers (base-renderer.h, renderer-id.h, renderer-registry.h,
frame-context.h) - and, in the one file that ties config/capacities.h to them,
the shader tuning headers - and may not use a concrete
renderer's name in code (comments are ignored).
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CORE_DIRS = [
    f"lib/{tree}/{module}"
    for tree in ("src", "include", "internal")
    for module in ("core", "config", "buffer")
]
# The one file of core that may include the shader tuning headers: it ties the
# public capacities (config/capacities.h) to them. A public header never does.
TUNING_ALLOWED_IN = {"lib/src/config/capacities-check.cpp"}
ALLOWED_INCLUDES = {
    "base-renderer.h",
    "renderer-id.h",
    "renderer-registry.h",
    "frame-context.h",
}
CONCRETE = re.compile(r"\b(Neon|NeonInstance|NeonPrograms|Droplets|LensFlare|Spotlight|Debug)Renderer\b|\b(NeonInstance|NeonPrograms)\b")
# Every spelling of an include that reaches into renderer/: "renderer/x.h",
# <renderer/x.h> and "../renderer/x.h" alike. The allow-list below is the whole
# of what core may name there - anything else under renderer/ is a failure, so
# a new renderer header cannot slip in by a form the check did not think of.
INCLUDE = re.compile(r'#\s*include\s*[<"]([^>"]*\brenderer/([^>"]+))[>"]')


# A comment or a string/char literal, whichever comes first, so a `//` or `/*`
# inside a string does not start a comment and a quote inside a comment does not
# start a string (the approach of check-neon-isolation.py). String literals are
# KEPT here: an include's path is one, and a renderer's name in a log string is
# still a dependency worth seeing.
TOKEN = re.compile(
    r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'""",
    re.S,
)


def strip_comments(text):
    def blank(match):
        token = match.group(0)
        if token.startswith(("//", "/*")):
            return "\n" * token.count("\n")
        return token

    return TOKEN.sub(blank, text)


def scan(code, rel):
    """Problems in one source's text, as (line, message)."""
    found = []
    for number, line in enumerate(strip_comments(code).split("\n"), 1):
        inc = INCLUDE.search(line)
        if inc:
            name = inc.group(2)
            tuning_ok = name.endswith("-tuning.h") and rel in TUNING_ALLOWED_IN
            if name not in ALLOWED_INCLUDES and not tuning_ok:
                found.append((number, f"includes renderer/{name}"))
        if CONCRETE.search(line):
            found.append((number, f"names a concrete renderer: {line.strip()}"))
    return found


def self_test():
    cases = [
        ("concrete name", "NeonRenderer r;\n", True),
        ("concrete include", '#include "renderer/neon/neon-renderer.h"\n', True),
        ("allowed include", '#include "renderer/base-renderer.h"\n', False),
        ("comment only", "// NeonRenderer\n/* DropletsRenderer */\nint x;\n", False),
        ("// inside a string, then a violation",
         'const char* u = "http://x"; NeonRenderer r;\n', True),
        ("/* inside a string, then a violation",
         'const char* u = "/*"; NeonRenderer r; const char* v = "*/";\n', True),
        ("quote inside a comment hides nothing", '// it\'s\nNeonRenderer r;\n', True),
        ("string holding a name is seen", 'const char* n = "SpotlightRenderer";\n', True),
    ]
    bad = 0
    for name, text, expect_fail in cases:
        failed = bool(scan(text, "lib/src/core/x.cpp"))
        if failed != expect_fail:
            print(f"self-test FAILED: {name}: expected {'a violation' if expect_fail else 'none'}")
            bad += 1
    print("core-renderer-free self-test: " + ("ok" if not bad else f"{bad} failure(s)"))
    return 1 if bad else 0


def main():
    if "--self-test" in sys.argv:
        return self_test()
    problems = []
    for d in CORE_DIRS:
        for path in sorted((ROOT / d).rglob("*")):
            if path.suffix not in (".h", ".cpp", ".hpp", ".cc"):
                continue
            rel = str(path.relative_to(ROOT))
            for number, message in scan(path.read_text(encoding="utf-8"), rel):
                problems.append(f"{rel}:{number}: {message}")
    for p in problems:
        print(p)
    if problems:
        print(f"{len(problems)} core file(s) depend on a concrete renderer", file=sys.stderr)
        return 1
    print("core names no concrete renderer")
    return 0


if __name__ == "__main__":
    sys.exit(main())

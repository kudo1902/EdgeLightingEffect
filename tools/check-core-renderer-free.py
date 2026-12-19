#!/usr/bin/env python3
"""Fails if the effect's core names a concrete renderer.

Core is lib/src/core, lib/include/core, lib/internal/core and the code in lib/capi. Adding a
built-in layer must touch none of it: the effect asks RendererRegistry for a
renderer by id, and the one file that names the classes is
lib/src/renderer/builtin-renderers.cpp. So core may include only the renderer
interface headers (base-renderer.h, renderer-id.h, renderer-registry.h,
frame-context.h) - and, in the one file that ties core/capacities.h to them,
the shader tuning headers - and may not use a concrete
renderer's name in code (comments are ignored).
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CORE_DIRS = ["lib/src/core", "lib/include/core", "lib/internal/core", "lib/capi"]
# The one file of core that may include the shader tuning headers: it ties the
# public capacities (core/capacities.h) to them. A public header never does.
TUNING_ALLOWED_IN = {"lib/src/core/capacities-check.cpp"}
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


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def main():
    problems = []
    for d in CORE_DIRS:
        for path in sorted((ROOT / d).rglob("*")):
            if path.suffix not in (".h", ".cpp", ".hpp", ".cc"):
                continue
            code = strip_comments(path.read_text(encoding="utf-8"))
            for number, line in enumerate(code.split("\n"), 1):
                inc = INCLUDE.search(line)
                if inc:
                    name = inc.group(2)
                    rel = str(path.relative_to(ROOT))
                    tuning_ok = name.endswith("-tuning.h") and rel in TUNING_ALLOWED_IN
                    if name not in ALLOWED_INCLUDES and not tuning_ok:
                        problems.append(f"{path.relative_to(ROOT)}:{number}: includes renderer/{name}")
                if CONCRETE.search(line):
                    problems.append(f"{path.relative_to(ROOT)}:{number}: names a concrete renderer: {line.strip()}")
    for p in problems:
        print(p)
    if problems:
        print(f"{len(problems)} core file(s) depend on a concrete renderer", file=sys.stderr)
        return 1
    print("core names no concrete renderer")
    return 0


if __name__ == "__main__":
    sys.exit(main())

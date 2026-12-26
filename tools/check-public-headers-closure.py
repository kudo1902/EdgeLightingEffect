#!/usr/bin/env python3
"""Fails if a GL-free header's include closure leaves the GL-free headers.

Every header under lib/include that `--gl-headers` (a regex on its path there,
EDGE_LIGHTING_GL_HEADERS_REGEX in lib/CMakeLists.txt) does not match is compiled
with ONLY `-I lib/include` and glm (`-MM`, the compiler's own dependency
output). The closure of each must stay inside the GL-free headers and glm:
nothing under glad/ or KHR/, nothing from the GL kit, no concrete renderer, no
tuning header. A header that reaches for one fails to resolve or shows up in the
closure.

`-MM` leaves system headers out, so a GL-free header that includes the host's
own GL header (<OpenGL/gl3.h>, <GLES3/gl3.h>, <EGL/egl.h>) would pass it. The
full list (`-M`) is therefore taken too, and any system header that resolves
under a GL framework or a GL/, GLES*/, EGL/ or KHR/ directory fails: a glad host
that includes such a header after glad dies with "gl.h included before glad",
and the two host builds cannot see it (include guards make it harmless).

A header added to lib/include is covered with no edit here.
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

FORBIDDEN_PARTS = ("glad", "KHR")
GL_FRAMEWORKS = ("OpenGL.framework", "OpenGLES.framework")
GL_DIR = re.compile(r"^(GL|GLES\d*|EGL|KHR)$")


def native_gl_part(path):
    """The part of a path that makes it a native GL header, else None."""
    for part in Path(path).parts[:-1]:
        if part in GL_FRAMEWORKS or GL_DIR.match(part):
            return part
    return None


def closure(compiler, header, public_root, glm_dir, extra, flag="-MM"):
    cmd = [compiler, "-std=c++17", "-x", "c++", flag, "-I", str(public_root), "-I", str(glm_dir), *extra, str(header)]
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode != 0:
        return None, result.stderr.strip().splitlines()[:3]
    text = result.stdout.replace("\\\n", " ")
    deps = text.split(":", 1)[1].split()
    return [Path(d) for d in deps], []


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", required=True)
    parser.add_argument("--public-root", required=True, help="lib/include")
    parser.add_argument("--glm-dir", required=True, help="a directory holding glm/ and nothing else")
    parser.add_argument("--gl-headers", required=True, help="regex: the headers that may include GL")
    parser.add_argument("--isysroot")
    args = parser.parse_args()

    root = Path(args.public_root).resolve()
    glm = Path(args.glm_dir)
    extra = ["-isysroot", args.isysroot] if args.isysroot else []
    gl_headers = re.compile(args.gl_headers)
    everything = sorted(root.rglob("*.h"))
    headers = [h for h in everything if not gl_headers.search(h.relative_to(root).as_posix())]
    if not headers or len(headers) == len(everything):
        print("--gl-headers matches every header or none: the split is wrong", file=sys.stderr)
        return 1
    public = {h.resolve() for h in headers}

    problems = []
    for header in headers:
        deps, errors = closure(args.compiler, header, root, glm, extra)
        if deps is None:
            problems.append(f"{header.relative_to(root)}: does not compile on lib/include + glm alone: {' | '.join(errors)}")
            continue
        for dep in deps:
            # glm is compared by the path the compiler printed (the glm
            # directory may be a symlink to the real one), the public headers
            # by their real path.
            inside_glm = str(dep).startswith(str(glm) + "/")
            if dep.suffix not in (".h", ".hpp", ".hh", ".inl", ".inc"):
                continue  # not a header: the SDK's own bookkeeping (SDKSettings.json)
            resolved = dep.resolve()
            if resolved in public or inside_glm:
                continue
            bad = [p for p in FORBIDDEN_PARTS if p in resolved.parts]
            if root in resolved.parents:
                why = "a GL header, see EDGE_LIGHTING_GL_HEADERS_REGEX"
            else:
                why = f"under {bad[0]}/" if bad else "not a library header"
            problems.append(f"{header.relative_to(root)}: includes {resolved} ({why})")
        full, errors = closure(args.compiler, header, root, glm, extra, flag="-M")
        if full is None:
            problems.append(f"{header.relative_to(root)}: -M failed: {' | '.join(errors)}")
            continue
        for dep in full:
            part = native_gl_part(dep)
            if part:
                problems.append(f"{header.relative_to(root)}: includes {dep} (a native GL header, under {part}/)")
    for problem in problems:
        print(problem)
    if problems:
        print(f"{len(problems)} public-header closure violation(s)", file=sys.stderr)
        return 1
    print(f"{len(headers)} GL-free headers: closure stays inside them and glm")
    return 0


if __name__ == "__main__":
    sys.exit(main())

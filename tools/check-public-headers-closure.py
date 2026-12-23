#!/usr/bin/env python3
"""Fails if a public header's include closure leaves the public headers.

Every header under lib/include OUTSIDE lib/include/gl (the GL kit, which
includes glad's header by design) is compiled with ONLY `-I lib/include` and glm
(`-MM`, the compiler's own dependency output). The closure of each must stay
inside lib/include and glm: nothing under glad/, KHR/ or internal/, nothing in
the kit, and no header that is not itself public (a tuning header, a concrete
renderer). A header that reaches for one fails to resolve or shows up in the
closure.

`-MM` leaves system headers out, so a public header that includes the host's
own GL header (<OpenGL/gl3.h>, <GLES3/gl3.h>, <EGL/egl.h>) would pass it. The
full list (`-M`) is therefore taken too, and any system header that resolves
under a GL framework or a GL/, GLES*/, EGL/ or KHR/ directory fails: a glad host
that includes such a public header after glad dies with "gl.h included before
glad", and the two host builds cannot see it (include guards make it harmless).

The public set is the glob of lib/include by default, so a header added there
is covered with no edit here. `--public-list FILE` replaces the glob with the
names in FILE (one path relative to lib/include per line): how this check is
run against a tree from before the split, whose lib/include still holds the
internal headers.
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

FORBIDDEN_PARTS = ("glad", "KHR", "internal")
KIT_DIR = "gl"  # lib/include/gl: the GL kit, outside the GL-free set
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
    parser.add_argument("--public-list")
    parser.add_argument("--isysroot")
    args = parser.parse_args()

    root = Path(args.public_root).resolve()
    glm = Path(args.glm_dir)
    extra = ["-isysroot", args.isysroot] if args.isysroot else []
    if args.public_list:
        names = [n.strip() for n in Path(args.public_list).read_text().splitlines() if n.strip()]
        headers = sorted(root / n for n in names)
    else:
        headers = sorted(root.rglob("*.h"))
    kit = (root / KIT_DIR).resolve()
    headers = [h for h in headers if kit not in h.resolve().parents]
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
            if kit in resolved.parents:
                why = "in the GL kit, lib/include/gl"
            else:
                why = f"under {bad[0]}/" if bad else "not a public header"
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
    print(f"{len(headers)} GL-free public headers: closure stays inside lib/include and glm")
    return 0


if __name__ == "__main__":
    sys.exit(main())

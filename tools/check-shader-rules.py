#!/usr/bin/env python3
"""Checks the shader rules CLAUDE.md states and desktop GL cannot catch (I127).

Over lib/shaders/**/*.{vert,frag,glsl} and the four lib/include/renderer/*/*-tuning.h:

1. No bare uniform array: `uniform vec4 uFoo[4];` (any qualifiers) outside a
   uniform block. It compiles and runs on desktop GL and is not available on the
   restricted targets the library ships against. Per-index data goes in a
   `layout(std140) uniform Name { ... };` block, whose members may be arrays.
2. ASCII only, comments included (a shader source is embedded as a raw string).
3. quad.vert declares `invariant gl_Position`: the blit and the edge ring draw
   through it and tile the frame only if their positions agree bit for bit.
4. No derivative (fwidth, dFdx, dFdy) inside lens-flare.frag's circle(): its
   gates make the control flow non-uniform, where a derivative is undefined.
5. No absolute-time uniform: no `uTime`, and no uniform whose name ends in
   `Time` except the phases ALLOWED_TIME_UNIFORMS lists, each reduced on the CPU
   to a bounded value before the shader sees it.
6. No sampler type but sampler2D: the generator's GLSL ES prologue gives that one
   its precision (V39), and ES has no default at all for most of the others.

`--self-test` runs every rule on crafted snippets, failing and passing, and is
registered as its own ctest. Comments are stripped first (`//`, `/* */`), without
being fooled by a comment marker inside a "..." string.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SHADER_DIR = "lib/shaders"
SHADER_SUFFIXES = (".vert", ".frag", ".glsl")
TUNING_GLOB = "lib/include/renderer/*/*-tuning.h"
MIN_FILES = 30

# Uniforms named ...Time that a shader may declare, and why each is not an
# absolute time (CLAUDE.md: no shader is handed an absolute time).
ALLOWED_TIME_UNIFORMS = {
    "uDropTime": "droplets: the clock reduced on the CPU by DROPLET_TIME_PERIOD, wrapped seamlessly",
}

TOKEN = re.compile(r'''//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"''', re.S)


def strip_comments(text):
    """Blank comments, keeping newlines and string literals as they are."""

    def blank(match):
        token = match.group(0)
        if token.startswith(("//", "/*")):
            return "\n" * token.count("\n")
        return token

    return TOKEN.sub(blank, text)


def line_of(text, index):
    return text.count("\n", 0, index) + 1


def rule_uniform_arrays(code):
    """Yield (line, message) for a uniform declaration with an array declarator."""
    for match in re.finditer(r"\buniform\b", code):
        end = len(code)
        for stop in (";", "{"):
            at = code.find(stop, match.end())
            if at != -1:
                end = min(end, at)
        if end < len(code) and code[end] == "{":
            continue  # a uniform block: its members may be arrays
        declaration = code[match.start():end]
        if "[" in declaration:
            yield line_of(code, match.start()), "bare uniform array: " + " ".join(declaration.split())


def rule_ascii(raw):
    for number, line in enumerate(raw.split(b"\n"), 1):
        bad = [b for b in line if b >= 0x80]
        if bad:
            yield number, f"non-ASCII byte 0x{bad[0]:02x}"


def rule_invariant(code):
    if not re.search(r"\binvariant\s+gl_Position\s*;", code):
        yield 1, "quad.vert must declare `invariant gl_Position;`"


def function_body(code, name):
    match = re.search(r"\b" + re.escape(name) + r"\s*\([^)]*\)\s*\{", code)
    if not match:
        return None, 0
    depth = 0
    for i in range(match.end() - 1, len(code)):
        if code[i] == "{":
            depth += 1
        elif code[i] == "}":
            depth -= 1
            if depth == 0:
                return code[match.end():i], match.end()
    return code[match.end():], match.end()


def rule_circle_derivative(code):
    body, start = function_body(code, "circle")
    if body is None:
        yield 1, "circle() not found in lens-flare.frag: the rule has lost its target"
        return
    for match in re.finditer(r"\b(fwidth|dFdx|dFdy)\b", body):
        yield line_of(code, start + match.start()), f"derivative {match.group(1)} inside circle()"


def rule_time_uniform(code):
    for match in re.finditer(r"\buniform\b[^;{]*;", code):
        for name in re.findall(r"\b\w*Time\b", match.group(0)):
            if name not in ALLOWED_TIME_UNIFORMS:
                yield line_of(code, match.start()), f"absolute-time uniform {name}"


def rule_sampler_type(code):
    for match in re.finditer(r"\b(?!sampler2D\b)[iu]?sampler[1-9C]\w*", code):
        yield line_of(code, match.start()), (
            f"{match.group(0)}: only sampler2D has a precision on GLSL ES (generate-shaders.cmake sets it)")


def check_text(rel, raw):
    """All problems of one file as (line, message)."""
    problems = list(rule_ascii(raw))
    code = strip_comments(raw.decode("utf-8", errors="replace"))
    problems += rule_uniform_arrays(code)
    problems += rule_time_uniform(code)
    problems += rule_sampler_type(code)
    if rel.endswith("quad.vert"):
        problems += rule_invariant(code)
    if rel.endswith("lens-flare.frag"):
        problems += rule_circle_derivative(code)
    return problems


def self_test():
    legal_block = "layout(std140) uniform B { vec4 uFoo[4]; };\n"
    cases = [
        # (name, relative file name, text, expect a problem)
        ("bare array", "a.frag", "uniform vec4 uFoo[4];\n", True),
        ("array with qualifiers", "a.frag", "uniform highp vec4 uFoo[4];\n", True),
        ("array with layout", "a.frag", "layout(location = 1) uniform mediump float uFoo[N];\n", True),
        ("array in a block member", "a.frag", legal_block, False),
        ("array in a comment", "a.frag", "// uniform vec4 uFoo[4];\n/* uniform vec4 uBar[2]; */\n", False),
        ("plain uniform", "a.frag", "uniform vec4 uFoo;\n", False),
        ("non-ASCII", "a.frag", "// caf\u00e9\nint x;\n", True),
        ("ASCII", "a.frag", "// cafe\nint x;\n", False),
        ("quad.vert without invariant", "quad.vert", "void main() {}\n", True),
        ("quad.vert with invariant", "quad.vert", "invariant gl_Position;\nvoid main() {}\n", False),
        ("invariant only in a comment", "quad.vert", "// invariant gl_Position;\nvoid main() {}\n", True),
        ("fwidth in circle", "lens-flare.frag",
         "vec3 circle(vec2 p, float s)\n{\n    float w = fwidth(s);\n    return vec3(w);\n}\n", True),
        ("dFdx in circle", "lens-flare.frag",
         "vec3 circle(vec2 p, float s)\n{\n    if (s > 0.0) { return vec3(dFdx(s)); }\n    return vec3(0.0);\n}\n", True),
        ("fwidth in a comment and outside circle", "lens-flare.frag",
         "// fwidth(d) was here\nfloat k = fwidth(1.0);\nvec3 circle(vec2 p, float s)\n{\n    // no fwidth(s) here\n    return vec3(s);\n}\n", False),
        ("circle() missing", "lens-flare.frag", "float k = 1.0;\n", True),
        ("uTime", "a.frag", "uniform float uTime;\n", True),
        ("other Time uniform", "a.frag", "uniform highp float uElapsedTime;\n", True),
        ("allowed Time uniform", "a.frag", "uniform float uDropTime;\n", False),
        ("sampler2D", "a.frag", "uniform sampler2D uTex;\n", False),
        ("sampler2DArray", "a.frag", "uniform sampler2DArray uTex;\n", True),
        ("integer sampler", "a.frag", "uniform usampler2D uTex;\n", True),
        ("sampler1D in a comment", "a.frag", "// no sampler1D here\nint x;\n", False),
        ("Time in a comment", "a.frag", "// uniform float uTime;\n", False),
    ]
    bad = 0
    for name, rel, text, expect in cases:
        got = bool(check_text(rel, text.encode("utf-8")))
        if got != expect:
            print(f"self-test FAILED: {name}: expected {'a problem' if expect else 'none'}")
            bad += 1
    # The stripper: a comment marker inside a string does not start a comment.
    stripped = strip_comments('const char* s = "http://x"; uniform vec4 uFoo[2];\n')
    if "uFoo[2]" not in stripped:
        print("self-test FAILED: a // inside a string swallowed the rest of the line")
        bad += 1
    if "uBar" in strip_comments('/* "quote */ uniform vec4 uBar[2]; "\n'):
        pass  # a comment is blanked whole, whatever it quotes
    else:
        print("self-test FAILED: a quote inside a comment kept the comment")
        bad += 1
    print("shader-rules self-test: " + ("ok" if not bad else f"{bad} failure(s)"))
    return 1 if bad else 0


def main():
    if "--self-test" in sys.argv:
        return self_test()
    files = sorted(p for p in (ROOT / SHADER_DIR).rglob("*") if p.suffix in SHADER_SUFFIXES)
    files += sorted(ROOT.glob(TUNING_GLOB))
    problems = []
    for path in files:
        rel = path.relative_to(ROOT).as_posix()
        for number, message in check_text(rel, path.read_bytes()):
            problems.append(f"{rel}:{number}: {message}")
    for required in ("quad.vert", "lens-flare.frag"):
        if not any(p.name == required for p in files):
            problems.append(f"{required} not found: the check has lost its files")
    if len(files) < MIN_FILES:
        problems.append(f"only {len(files)} files found (expected at least {MIN_FILES}): the check has lost its files")
    for p in problems:
        print(p)
    if problems:
        print(f"shader-rules: {len(problems)} problem(s)")
        return 1
    print(f"shader-rules: ok ({len(files)} files)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Completeness check for the Config field table (lib/include/core/config-fields.h).

C++17 cannot enumerate a struct's members, so this asks clang: it dumps the
record layouts of config.h (-Xclang -fdump-record-layouts-complete), walks them
from EdgeLighting::Config down to the leaves (bool, int, uint32_t, float, a glm
vector, an enum), and compares the leaf paths and types with what the table
prints. Fails on a path the table lacks, a path the table has extra, or a type
that disagrees.

Usage: check-config-fields.py --clang CXX --config-header PATH --paths-binary PATH
                              [-I DIR ...] [--isysroot DIR]
"""
import argparse
import re
import subprocess
import sys
import tempfile
import os

ROOT = "EdgeLighting::Config"
VEC_TYPES = {"2": "VEC2", "3": "VEC3", "4": "VEC4"}


def dump_layouts(args):
    with tempfile.TemporaryDirectory() as tmp:
        source = os.path.join(tmp, "dump.cpp")
        with open(source, "w") as handle:
            handle.write('#include "%s"\n' % os.path.basename(args.config_header))
        cmd = [args.clang, "-std=c++17", "-fsyntax-only", "-Xclang", "-fdump-record-layouts-complete",
               "-I", os.path.dirname(args.config_header)]
        for include in args.include:
            cmd += ["-I", include]
        if args.isysroot:
            cmd += ["-isysroot", args.isysroot]
        cmd.append(source)
        result = subprocess.run(cmd, capture_output=True, text=True)
        if result.returncode != 0:
            sys.stderr.write(result.stderr)
            sys.exit("clang failed to dump the record layouts")
        return result.stdout


def parse_records(text):
    """record name -> [(type text, member name)] of the DIRECT members only."""
    records = {}
    current = None
    header = re.compile(r"^\s*0 \| (?:struct|class|union) (\S.*?)(?: \(empty\))?$")
    member = re.compile(r"^\s*\d+(?::\d+-\d+)? \| {3}(\S.*) (\S+)$")  # depth 1: three spaces after '|'
    for line in text.splitlines():
        if line.startswith("*** Dumping"):
            current = None
            continue
        match = header.match(line)
        if match and current is None:
            name = match.group(1)
            current = name if name.startswith("EdgeLighting::") else None
            if current:
                records[current] = []
            continue
        if current:
            m = member.match(line)
            if m:
                records[current].append((m.group(1), m.group(2)))
    return records


def classify(type_text):
    """('leaf', TYPE) | ('record', name) | ('vector', element name)."""
    if type_text.startswith("class std::vector<"):
        element = re.match(r"class std::vector<struct (EdgeLighting::\w+)>", type_text)
        if not element:
            sys.exit("a vector of something the checker does not know: " + type_text)
        return ("vector", element.group(1))
    vec = re.match(r"struct glm::vec<(\d), float>", type_text)
    if vec:
        return ("leaf", VEC_TYPES[vec.group(1)])
    if type_text.startswith("struct EdgeLighting::"):
        return ("record", type_text[len("struct "):])
    simple = {"_Bool": "BOOL", "bool": "BOOL", "int": "INT", "uint32_t": "UINT", "float": "FLOAT"}
    if type_text in simple:
        return ("leaf", simple[type_text])
    if re.fullmatch(r"\w+", type_text):
        return ("leaf", "ENUM")  # an enum class prints as its bare name
    sys.exit("a member type the checker does not know: " + type_text)


def expand(records, record, prefix, out):
    for type_text, name in records[record]:
        kind, value = classify(type_text)
        path = prefix + name
        if kind == "leaf":
            out[path] = value
        elif kind == "record":
            expand(records, value, path + ".", out)
        else:
            expand(records, value, path + "[].", out)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--clang", required=True)
    parser.add_argument("--config-header", required=True)
    parser.add_argument("--paths-binary", required=True)
    parser.add_argument("-I", dest="include", action="append", default=[])
    parser.add_argument("--isysroot")
    args = parser.parse_args()

    records = parse_records(dump_layouts(args))
    if ROOT not in records:
        sys.exit("clang's dump has no " + ROOT)
    expected = {}
    expand(records, ROOT, "", expected)

    printed = subprocess.run([args.paths_binary], capture_output=True, text=True, check=True).stdout
    table = {}
    for line in printed.splitlines():
        path, type_name = line.rsplit(" ", 1)
        if path in table:
            sys.exit("the table lists %s twice" % path)
        table[path] = type_name

    problems = []
    for path in sorted(set(expected) - set(table)):
        problems.append("config.h has the leaf %s (%s) but the table has no descriptor for it" % (path, expected[path]))
    for path in sorted(set(table) - set(expected)):
        problems.append("the table describes %s but config.h has no such leaf" % path)
    for path in sorted(set(table) & set(expected)):
        if table[path] != expected[path]:
            problems.append("%s: the table says %s, config.h's member is %s" % (path, table[path], expected[path]))
    if problems:
        print("\n".join(problems))
        sys.exit("config field table is out of step with config.h (%d problems)" % len(problems))
    print("config field table matches config.h: %d leaves" % len(expected))


if __name__ == "__main__":
    main()

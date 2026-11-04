#!/usr/bin/env python3
"""Puts newly generated functions into the existing generated tree, leaving everything else where it is.

A fresh codegen moves nearly every function to another file (587 of 76,921 stayed in place on 2026-11-03), and the PGO
profile is per file, so regenerating loses all of it. GCC finds a function's counts by its position in the file and
checks them against its control flow, so a replaced body loses only its own counts as long as the other functions keep
their order. That is why new `ieee_` copies go at the end of the file.

  tools/splice_functions.py NEW_TREE TARGET_TREE LIST   (LIST: one guest address per line, as 0x82XXXXXX)
Then tools/loop_barriers.py on the target; route_host_overrides.py runs at the CMake configure.
"""
import glob
import os
import re
import sys

PAT = re.compile(r"^DEFINE_REX_FUNC\((\w+)\)[^\n]*\{", re.M)


def split(text):
    """(functions by name: (start, end of its closing brace)), the text between stays with the function before it."""
    found = {}
    marks = list(PAT.finditer(text))
    for i, m in enumerate(marks):
        limit = marks[i + 1].start() if i + 1 < len(marks) else len(text)
        close = text.rfind("\n}\n", m.start(), limit)
        assert close >= 0, m[1]
        found[m[1]] = (m.start(), close + 3)
    return found


def main():
    new_tree, target, listing = sys.argv[1:4]
    wanted = {"sub_" + line.strip()[2:] for line in open(listing) if line.strip()}
    new_bodies = {}
    for path in glob.glob(new_tree + "/pinyon_shift_recomp.*.cpp"):
        text = open(path, errors="replace").read()
        for name, (a, b) in split(text).items():
            if name in wanted or name.removeprefix("ieee_") in wanted:
                new_bodies[name] = text[a:b]
    replaced = added = 0
    for path in sorted(glob.glob(target + "/pinyon_shift_recomp.*.cpp")):
        text = open(path, errors="replace").read()
        spans = split(text)
        here = [n for n in spans if n in wanted and n in new_bodies and text[spans[n][0]:spans[n][1]] != new_bodies[n]]
        if not here:
            continue
        for name in sorted(here, key=lambda n: -spans[n][0]):
            a, b = spans[name]
            text = text[:a] + new_bodies[name] + text[b:]
            replaced += 1
        copies = ["ieee_" + n for n in here if "ieee_" + n in new_bodies and "ieee_" + n not in spans]
        for name in copies:
            text = text.rstrip("\n") + "\n\n" + new_bodies[name]
            added += 1
        # Anything the new bodies call that this file's header does not declare.
        header = re.search(r'#include "(pinyon_shift_funcs\.\d+\.h)"\n', text)
        known = open(os.path.join(target, header[1]), errors="replace").read()
        used = set()
        for name in here + copies:
            used |= set(re.findall(r"\b((?:ieee_)?sub_8[0-9A-F]{7})\b", new_bodies[name]))
        missing = sorted(u for u in used if f"({u})" not in known)
        if missing:
            decls = "".join(f"DECLARE_REX_FUNC({u});\n" for u in missing)
            text = text[: header.end()] + decls + text[header.end():]
        open(path, "w").write(text)
    missed = wanted - set(new_bodies)
    print(f"{replaced} functions replaced, {added} ieee_ copies added; not in the new tree: {sorted(missed)}")


if __name__ == "__main__":
    main()

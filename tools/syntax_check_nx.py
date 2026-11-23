#!/usr/bin/env python3
"""-fsyntax-only on FH1-nx sources with the exact compile command ninja uses for the Switch build, minus LTO and PGO
(2026-11-18). compile_commands.json does not list the FH1 files, so the command comes from `ninja -t commands`.

    python3 tools/syntax_check_nx.py app/src/fh1_dk_graphics.cpp src/renderer/fh1_dk_smaa.cpp ...
"""
import shlex
import subprocess
import sys

BUILD = "out/nx-lto-novol"
NINJA = "/home/kaze/Port/pinyon-shift/.local/toolchain/ninja-1.13.2-linux/ninja"


def obj_for(src):
    for line in open(f"{BUILD}/build.ninja"):
        if line.startswith("build ") and "/" + src in line.split(":")[0] + line.split(":")[1][:300]:
            return line.split(":")[0][len("build "):].strip()


def check(src):
    obj = obj_for(src)
    if not obj:
        print(src, "no object in build.ninja")
        return 1
    cmd = subprocess.run([NINJA, "-C", BUILD, "-t", "commands", obj], capture_output=True, text=True).stdout.strip().split("\n")[-1]
    out, skip = [], False
    for a in shlex.split(cmd):
        if skip:
            skip = False
        elif a in ("-o", "-MF", "-MT", "-MQ"):
            skip = True
        elif not a.startswith(("-flto", "-fprofile", "-MD", "-MMD")):
            out.append(a)
    r = subprocess.run(out + ["-fsyntax-only"], cwd=BUILD, capture_output=True, text=True)
    errs = [l for l in r.stderr.split("\n") if "error" in l]
    print(src, "rc", r.returncode, len(errs), "errors")
    print("\n".join(errs[:8]))
    return r.returncode


if __name__ == "__main__":
    sys.exit(max(check(s) for s in sys.argv[1:]))

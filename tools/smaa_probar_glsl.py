#!/usr/bin/env python3
"""Assembles the three SMAA fragment shaders of src/renderer/fh1_dk_smaa.cpp the way the renderer does and compiles each
with glslangValidator (and the PC uam when it is built), so GLSL errors show up before a console run (2026-11-18)."""
import pathlib, re, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
cpp = (ROOT / "src/renderer/fh1_dk_smaa.cpp").read_text()
def raw(name):
    m = re.search(r"constexpr const char\* " + name + r" = R\"\((.*?)\)\";", cpp, re.S)
    return m.group(1)
fuente = (ROOT / "src/renderer/fh1_dk_smaa_fuente.inc").read_text().split('R"SMAA(', 1)[1].rsplit(')SMAA"', 1)[0]
bad = 0
MASK = [0]
for mask, (i, n) in [(m, (i, n)) for m in (0, 1) for i, n in enumerate(["kSmaaBordes", "kSmaaPesos", "kSmaaMezcla"])]:
    MASK[0] = mask
    src = raw("kSmaaPrelude") + fuente + raw(n)
    src = src.replace("\n", "\n#define SMAA_MASCARA %d\n" % (MASK[0]), 1)
    d = pathlib.Path(tempfile.mkdtemp())
    f = d / f"smaa{i}.frag"
    f.write_text(src)
    r = subprocess.run(["glslangValidator", "-V", "-S", "frag", "-o", str(d / "o.spv"), str(f)], capture_output=True, text=True)
    print(n, "mask", MASK[0], "rc", r.returncode, f)
    if r.returncode:
        print(r.stdout[:3000]); bad += 1
sys.exit(bad)

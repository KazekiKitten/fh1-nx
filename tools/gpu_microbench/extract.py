# The renderer's own GLSL (copies, SMAA) as it compiles it, and the textures the benchmark samples.
#   extract.py <glsl out> <romfs out> <1280x720 picture>
import re, struct, subprocess, sys
from pathlib import Path
glsl, romfs, picture = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3]
R = Path(__file__).resolve().parents[2]
dest, smaa = (R / "src/renderer" / f for f in ("fh1_dk_destinos.cpp", "fh1_dk_smaa.cpp"))
def raw(path, name):
    return re.search(name + r'(?:\[\])? = R"\((.*?)\)";', path.read_text(), re.S)[1]
(glsl / "copia_color.frag").write_text(raw(dest, "kFsCopiaColor"))
(glsl / "copia_z.frag").write_text(raw(dest, "kFsCopiaProfundidad"))
fuente = "".join(re.findall(r'R"[A-Z]*\((.*?)\)[A-Z]*"', (R / "src/renderer/fh1_dk_smaa_fuente.inc").read_text(), re.S))
assert "SMAANeighborhoodBlendingPS" in fuente
def pase(out, name, *defs):
    t = raw(smaa, "kSmaaPrelude") + fuente + raw(smaa, name)
    i = t.index("\n") + 1
    (glsl / f"{out}.frag").write_text(t[:i] + "".join(f"#define SMAA_{d}\n" for d in defs) + t[i:])
pase("smaa_a0", "kSmaaBordes", "MASCARA 1", "COPIA 1", "RAMPA 1")
pase("smaa_1", "kSmaaPesos", "MASCARA 1", "COPIA 1", "RAMPA 0")
pase("smaa_a2", "kSmaaMezcla", "MASCARA 1", "COPIA 1", "RAMPA 1")
pase("smaa_b0", "kSmaaBordes", "MASCARA 1", "COPIA 0", "RAMPA 0")
pase("smaa_b2", "kSmaaMezclaDr", "RAMPA 1", "NITIDEZ 0")
# The gamma ramp with two fetches (a 256x256 table of the red and green pairs) and without it, for its cost.
a0 = (glsl / "smaa_a0.frag").read_text()
i, j = a0.index("  ivec3 i = ivec3(clamp(col.rgb"), a0.index("b, 1.0);") + 8
(glsl / "smaa_r2.frag").write_text(a0[:i].replace("layout(std140", "layout(binding = 4) uniform sampler2D tex4;\nlayout(std140", 1) +
    "  ivec3 i = ivec3(clamp(col.rgb, 0.0, 1.0) * 255.0 + 0.5);\n  vec4 c = vec4(texelFetch(tex4, i.rg, 0).rg, texelFetch(tex3, ivec2(i.b, 0), 0).b, 1.0);" + a0[j:])
(glsl / "smaa_r0.frag").write_text(a0[:i] + "  vec4 c = vec4(col.rgb, 1.0);" + a0[j:])
curve = [round(255 * (i / 255) ** 0.9) for i in range(256)]
(romfs / "ramp2.rg").write_bytes(bytes(c for g in curve for r in curve for c in (r, g)))
for h, out in (("AreaTex.h", "area.rg"), ("SearchTex.h", "search.r")):
    t = (R / "thirdparty/smaa" / h).read_text()
    (romfs / out).write_bytes(bytes(int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]{2}\b", t[t.index("Bytes[]"):])))
(romfs / "ramp.rgba").write_bytes(b"".join(bytes([round(255 * (i / 255) ** 0.9)] * 3 + [255]) for i in range(256)))
subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", picture, "-vf", "scale=1280:720", "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgba", str(romfs / "picture.rgba")], check=True)
for n, size in (("area.rg", 160 * 560 * 2), ("search.r", 64 * 16), ("ramp.rgba", 1024), ("picture.rgba", 1280 * 720 * 4)):
    assert (romfs / n).stat().st_size == size, (n, (romfs / n).stat().st_size)

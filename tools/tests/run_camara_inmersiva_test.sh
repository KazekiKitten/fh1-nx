#!/usr/bin/env bash
# FH1-nx: builds and runs tools/tests/camara_inmersiva_test.cpp on the host.
# Runs synthetic CI tests always; when the real game archives exist locally, also tests copies in a
# temp directory with Fh1Archive/DecompressXmem and compares byte-for-byte with upstream Python.
set -euo pipefail
raiz="$(cd "$(dirname "$0")/../.." && pwd)"
salida="${TMPDIR:-/tmp}/fh1nx_camara_inmersiva_test"
mkdir -p "$salida"

g++ -std=c++20 -O1 -Wall -Wextra -I "$raiz/app/src" \
  "$raiz/tools/tests/camara_inmersiva_test.cpp" -o "$salida/test_synth"
"$salida/test_synth"

BASE_ZIP="/home/kaze/Port/game_root/media/camera.zip"
BASE_MANIFEST="/home/kaze/Port/game_root/media/zipmanifest.xml"
TU4_ZIP="/home/kaze/Port/FH1-nx/.local/game/title-update-v4/media.zip"
SDK="/home/kaze/Port/sdk-fh1nx"
PINYON_REPO="/home/kaze/Port/pinyon-shift"

if [[ -f "$BASE_ZIP" && -f "$BASE_MANIFEST" && -f "$TU4_ZIP" && -d "$SDK" ]]; then
  gcc -O1 -c "$SDK/thirdparty/libmspack/cabextract/mspack/lzxd.c" \
    -I "$SDK/thirdparty/libmspack/cabextract/mspack" -o "$salida/lzxd.o"
  g++ -std=c++23 -O1 -DFH1_CAMARA_TEST_REAL -DFMT_HEADER_ONLY \
    -I "$raiz/app/src" -I "$raiz/app/pinyon/src" \
    -I "$SDK/include" -I "$SDK/thirdparty/libmspack/cabextract/mspack" \
    "$raiz/tools/tests/camara_inmersiva_test.cpp" \
    "$raiz/app/pinyon/src/ui/hostui/fh1_archive.cpp" \
    "$SDK/src/system/lzx.cpp" \
    "$salida/lzxd.o" \
    -o "$salida/test_real"

  cp "$BASE_ZIP" "$salida/base_in.zip"
  cp "$BASE_MANIFEST" "$salida/base_in.xml"
  cp "$TU4_ZIP" "$salida/tu4_in.zip"

  "$salida/test_real" --real "$salida/base_in.zip" "CameraPhysics.xml" 0 \
    "$salida/base_out.zip" "$salida/base_in.xml" "$salida/base_out.xml" "$salida/base_patched.xml"
  "$salida/test_real" --real "$salida/tu4_in.zip" "camera/cameraphysics.xml" 1 \
    "$salida/tu4_out.zip" "-" "-" "$salida/tu4_patched.xml"

  if [[ -d "$PINYON_REPO" ]]; then
    python3 - "$PINYON_REPO" "$salida" <<'PY'
import subprocess, sys, struct
import xml.etree.ElementTree as ET
from pathlib import Path

repo, out = Path(sys.argv[1]), Path(sys.argv[2])
mod_src = subprocess.check_output(
    ["git", "-C", str(repo), "show", "origin/main:tools/build-mod-archives.py"], text=True)
ns = {"__name__": "build_mod_archives", "__file__": str(repo / "tools" / "build-mod-archives.py")}
exec(compile(mod_src, "build-mod-archives.py", "exec"), ns)

def strip_head_tracking(patch_bytes):
    root = ET.fromstring(patch_bytes)
    for cam in root:
        if cam.tag in ("DriverCam", "Hood"):
            to_rm = []
            for layer in cam:
                seed = layer.get("NoiseSeed", "")
                if seed and any(seed.endswith(t) for t in (".042900", ".043100", ".043300", ".043500", ".043700", ".043900")):
                    to_rm.append(layer)
            for layer in to_rm:
                cam.remove(layer)
            cam.set("NumLayers", str(int(cam.get("NumLayers")) - len(to_rm)))
    return ET.tostring(root, encoding="utf-8")

def check_archive(label, in_zip, out_zip, member, patched_xml, merge_ref_path, in_manifest=None, out_manifest=None):
    orig = in_zip.read_bytes()
    cpp_rebuilt = out_zip.read_bytes()
    repl = patched_xml.read_bytes()
    py_rebuilt, dirstart, dirsize, direntries = ns["rebuild"](orig, {member: repl})
    assert cpp_rebuilt == py_rebuilt, f"{label}: rebuilt zip differs from upstream python rebuild()"
    # Verify every non-target member's bytes match original verbatim.
    orig_recs, _ = ns["read_central"](orig)
    new_recs, _ = ns["read_central"](cpp_rebuilt)
    assert len(orig_recs) == len(new_recs), f"{label}: member count changed"
    for (_, oi), (_, ni) in zip(orig_recs, new_recs):
        if oi["name"].replace("/", "\\").lower() == member:
            assert ni["method"] == 0 and ni["compressed"] == len(repl)
            continue
        assert oi["method"] == ni["method"] and oi["crc"] == ni["crc"]
        assert oi["compressed"] == ni["compressed"] and oi["size"] == ni["size"]
        oh = ns["LOCAL"].unpack_from(orig, oi["offset"])
        ob = oi["offset"] + ns["LOCAL"].size + oh[9] + oh[10]
        nh = ns["LOCAL"].unpack_from(cpp_rebuilt, ni["offset"])
        nb = ni["offset"] + ns["LOCAL"].size + nh[9] + nh[10]
        assert orig[ob:ob + oi["compressed"]] == cpp_rebuilt[nb:nb + ni["compressed"]]
    # Verify patched XML matches upstream merge_xml (without head-tracking layers) on the 5 cameras.
    merge_raw = subprocess.check_output(["git", "-C", str(repo), "show", f"origin/main:{merge_ref_path}"])
    merge_no_ht = strip_head_tracking(merge_raw)
    cpp_root = ET.fromstring(repl)
    ref_root = ET.fromstring(merge_no_ht)
    for ref_cam in ref_root:
        cpp_cam = cpp_root.find(ref_cam.tag)
        assert cpp_cam is not None, f"{label}: missing camera {ref_cam.tag}"
        assert cpp_cam.get("NumLayers") == ref_cam.get("NumLayers"), (
            f"{label}: {ref_cam.tag} NumLayers {cpp_cam.get('NumLayers')} != {ref_cam.get('NumLayers')}")
        ref_layers = [dict(l.attrib) for l in ref_cam]
        for l in ref_layers:
            l.pop("pinyon-add", None)
        tail = [dict(l.attrib) for l in list(cpp_cam)[-len(ref_layers):]]
        assert tail == ref_layers, f"{label}: {ref_cam.tag} appended layers differ from upstream"
    if in_manifest and out_manifest:
        raw_m = in_manifest.read_bytes()
        bom = raw_m.startswith(b"\xef\xbb\xbf")
        m_text = raw_m.decode("utf-8-sig")
        ns["check_supported"](orig, m_text, "media/camera.zip")
        py_m = ns["update_manifest"](m_text, "media/camera.zip", dirstart, dirsize, direntries)
        expected_m = (b"\xef\xbb\xbf" if bom else b"") + py_m.encode("utf-8")
        assert out_manifest.read_bytes() == expected_m, f"{label}: manifest differs from upstream python"
    print(f"PASS: upstream byte-for-byte + XML match for {label} (members={len(new_recs)}, size={len(cpp_rebuilt)}, dirstart={dirstart}, dirsize={dirsize}, direntries={direntries})")

check_archive("base", out / "base_in.zip", out / "base_out.zip", "cameraphysics.xml",
              out / "base_patched.xml",
              "mods_src/builtin/immersive_camera/merge/media/camera.zip/CameraPhysics.xml",
              out / "base_in.xml", out / "base_out.xml")
if (out / "tu4_patched.xml").exists():
    check_archive("tu4", out / "tu4_in.zip", out / "tu4_out.zip", "camera\\cameraphysics.xml",
                  out / "tu4_patched.xml",
                  "mods_src/builtin/immersive_camera/merge-update/media.zip/camera/cameraphysics.xml")
PY
  fi
fi

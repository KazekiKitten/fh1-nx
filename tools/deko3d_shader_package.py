#!/usr/bin/env python3
"""banjo-nx (deko3d renderer, docs/deko3d-renderer.md section 5): the game shaders' uam GLSL, packaged for the NRO.

    python tools/deko3d_shader_package.py [--glsl .local/shaders/deko3d2/out/glsl ...] [--out out/switch/shaders]

Input: tools/deko3d_shaders.py's GLSL after tools/deko3d_glsl_opt.py (glsl_opt, 2026-10-18: one <vs|ps>_<HASH>.glsl per
shader, HASH the shader container's hash as Renut's shader cache keys it). Output: deko3d_glsl.bin, embedded in the NRO by deko3d_glsl_switch.cpp (.incbin, as
tools/renut_switch_shader_cache.py does with the SPIR-V). Each shader is compressed alone with a dictionary trained on
all of them, so the console unpacks only the ones it compiles variants of (all of them unpacked would be 158 MB).

deko3d_glsl.bin, little endian:
  header (32 bytes): "BDKG", version 1, count, dictionary size, table offset, data offset, 2 x 0
  dictionary (zstd, trained by zstd --train)
  table, sorted by hash, 56 bytes an entry: u64 hash, u32 data offset, u32 compressed size, u32 size, u32 stage
    (0 vertex, 4 fragment: DkStage), u32 x 8 the boolean specialization constants (ids 1000..1255) the shader has
  data: one zstd frame per shader (dictionary compressed)
The package is game data: the build tree and the NRO only.
"""
import argparse
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# FH1-nx: zstd from PATH (devkitPro's msys2 copy on Windows, as banjo-nx had it hard-coded).
ZSTD = shutil.which('zstd') or r'C:\devkitPro\msys2\usr\bin\zstd.exe'


def fwd(p):
    return p.replace('\\', '/')


def bound_inputs(caches):
    """FH1-nx: {container hash: [(input index, usage, usage index)]} of the vertex inputs vfetchBound reads, from
    XenosRecomp's shader cache files (g_shaderCacheEntries: the two fields after the floatConstants array are the
    shader's range of g_shaderVertexInputs; an input's flags bit 2 marks it bound). vfetchBound's index is the input's place in that
    range, which the GLSL does not carry: an element read only that way is no GLSL input."""
    out = {}
    for path in caches:
        if not os.path.isfile(path):
            continue
        text = open(path, encoding='utf-8').read()
        head, _, rest = text.partition('ShaderVertexInput g_shaderVertexInputs[] = {')
        inputs = [tuple(int(v) for v in m.groups())
                  for m in re.finditer(r'^\t\{ (\d+), (\d+), (\d+), (\d+), (\d+), (\d+), (\d+) \},$',
                                       rest.partition('};')[0], re.M)]
        for m in re.finditer(r'^\t\{ 0x([0-9A-F]+), (.*) \},$', head, re.M):
            fields = re.sub(r'\{[^}]*\}', 'x', m.group(2)).split(', ')
            first, count = int(fields[9]), int(fields[10])
            bound = [(k, u, i) for k, (u, i, _, _, flags, _, _) in enumerate(inputs[first:first + count]) if flags & 4]
            if bound:
                out[int(m.group(1), 16)] = bound
    return out


def main():
    ap = argparse.ArgumentParser()
    # FH1-nx: several folders (the game's shaders and Direct3D's own, tools/fh1_wrap_d3d_shaders.py).
    ap.add_argument('--glsl', nargs='+', default=[os.path.join(ROOT, '.local', 'shaders', 'deko3d2', 'out', 'glsl'),
                                                  os.path.join(ROOT, '.local', 'shaders', 'wrapped_out', 'out', 'glsl')])
    ap.add_argument('--out', default=os.path.join(ROOT, 'out', 'switch', 'shaders'))
    # FH1-nx: XenosRecomp's shader cache files (its second argument) of the runs that made the GLSL.
    ap.add_argument('--cache', nargs='+', default=[os.path.join(ROOT, '.local', 'shaders', 'cache_run', 'shader_cache.cpp'),
                                                   os.path.join(ROOT, '.local', 'shaders', 'wrapped_out', 'spirv_pass.cpp')])
    ap.add_argument('--level', default='19')
    a = ap.parse_args()
    paths = {}
    for folder in a.glsl:
        if not os.path.isdir(folder):
            continue
        for f in os.listdir(folder):
            if re.fullmatch(r'(vs|ps)_[0-9A-F]{16}\.glsl', f):
                if f in paths:
                    sys.exit(f'deko3d_shader_package: {f} is in {paths[f]} and in {folder}')
                paths[f] = os.path.join(folder, f)
    names = sorted(paths)
    if not names:
        sys.exit(f'deko3d_shader_package: no shaders in {a.glsl}')
    os.makedirs(a.out, exist_ok=True)
    bound = bound_inputs(a.cache)
    with tempfile.TemporaryDirectory(dir=a.out) as tmp:
        # FH1-nx: each shader's text as packaged: a vertex shader with bound inputs gets a "// fh1-bound=" line after
        # its banjo-dk line (src/renderer/fh1_dk_shaders.h, UsoShader::atados).
        src = os.path.join(tmp, 'src')
        os.makedirs(src, exist_ok=True)
        with_bound = 0
        for n in names:
            text = open(paths[n], 'rb').read()
            inputs = bound.get(int(n[3:19], 16)) if n.startswith('vs_') else None
            if inputs:
                line = ('// fh1-bound=' + ','.join(f'{k}:{u}.{i}' for k, u, i in inputs) + '\n').encode()
                first = text.index(b'\n', text.index(b'// banjo-dk ')) + 1
                text = text[:first] + line + text[first:]
                with_bound += 1
            open(os.path.join(src, n), 'wb').write(text)
        if bound and not with_bound:
            sys.exit('deko3d_shader_package: the shader cache files name no shader of the package')
        print(f'deko3d_shader_package: {with_bound} vertex shaders with bound inputs (fh1-bound)')
        paths = {n: os.path.join(src, n) for n in names}
        files = [fwd(os.path.relpath(paths[n])) for n in names]
        dict_path = fwd(os.path.relpath(os.path.join(tmp, 'dict')))
        subprocess.run([ZSTD, '--train', '-q', '--maxdict=131072', '-o', dict_path] + files, check=True)
        zdir = fwd(os.path.relpath(os.path.join(tmp, 'z')))
        os.makedirs(zdir, exist_ok=True)
        for i in range(0, len(files), 300):
            subprocess.run([ZSTD, f'-{a.level}', '-q', '-f', '-D', dict_path, '--output-dir-flat', zdir] + files[i:i + 300],
                           check=True)
        dictionary = open(dict_path, 'rb').read()
        entries = []
        data = bytearray()
        for n in names:
            text = open(paths[n], 'rb').read()
            comp = open(os.path.join(zdir, n + '.zst'), 'rb').read()
            h = int(n[3:19], 16)
            stage = 4 if n.startswith('ps_') else 0
            mask = [0] * 8
            for m in re.finditer(rb'#define SPIRV_CROSS_CONSTANT_ID_(\d+) ', text):
                i = int(m.group(1))
                if 1000 <= i < 1256:
                    mask[(i - 1000) // 32] |= 1 << ((i - 1000) % 32)
            entries.append((h, len(data), len(comp), len(text), stage, mask))
            data += comp
            data += b'\0' * (-len(data) % 8)
    entries.sort(key=lambda e: e[0])
    header_size = 32
    dict_off = header_size
    table_off = dict_off + len(dictionary)
    table_off += -table_off % 8
    data_off = table_off + 56 * len(entries)
    out = bytearray(struct.pack('<4sIIIIIII', b'BDKG', 1, len(entries), len(dictionary), table_off, data_off, 0, 0))
    out += dictionary
    out += b'\0' * (table_off - len(out))
    for h, off, csize, size, stage, mask in entries:
        out += struct.pack('<QIIII8I', h, off, csize, size, stage, *mask)
    out += data
    bin_path = os.path.join(a.out, 'deko3d_glsl.bin')
    open(bin_path + '.tmp', 'wb').write(out)
    os.replace(bin_path + '.tmp', bin_path)
    incbin = fwd(os.path.abspath(bin_path))
    digest = hashlib.sha256(out).hexdigest()[:16]
    cpp = ('// banjo-nx (deko3d renderer): the game shaders\' uam GLSL (tools/deko3d_shader_package.py), embedded by the\n'
           f'// assembler. sha-256 {digest}, {len(out)} bytes, {len(entries)} shaders. Game data: build tree and NRO only.\n'
           '#include <cstddef>\n#include <cstdint>\n'
           '__asm__(".section .rodata.banjo_deko3d_glsl,\\"a\\"\\n"\n'
           '        ".global g_deko3dGlslPackage\\n"\n'
           '        ".type g_deko3dGlslPackage, %object\\n"\n'
           '        ".balign 16\\n"\n'
           '        "g_deko3dGlslPackage:\\n"\n'
           '        ".incbin \\"' + incbin + '\\"\\n"\n'
           '        ".size g_deko3dGlslPackage, .-g_deko3dGlslPackage\\n"\n'
           '        ".previous\\n");\n'
           f'extern const size_t g_deko3dGlslPackageSize = {len(out)};\n')
    cpp_path = os.path.join(a.out, 'deko3d_glsl_switch.cpp')
    open(cpp_path + '.tmp', 'w', encoding='utf-8').write(cpp)
    os.replace(cpp_path + '.tmp', cpp_path)
    raw = sum(e[3] for e in entries)
    print(f'deko3d_shader_package: {len(entries)} shaders, {raw >> 20} MB of GLSL -> {len(out) >> 10} KB '
          f'(dictionary {len(dictionary) >> 10} KB) at {bin_path}')


if __name__ == '__main__':
    main()

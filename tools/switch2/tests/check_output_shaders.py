#!/usr/bin/env python3
"""Compiles the output pass's shaders (ramp, FSR 1 EASU and RCAS) with the Switch 2's own compiler, on the PC.

    python tools/switch2/tests/check_output_shaders.py --elf <uam2emu.elf> [--jobs N]

The console compiles these the first time each is used, so nothing else on the PC says whether it can. The text is read
from src/renderer/fh1_dk_destinos.cpp and given the same #defines (ShaderRampa, ShaderFsrEasu, ShaderFsrRcas).
"""
import argparse
import itertools
import multiprocessing
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
sys.path.insert(0, os.path.join(ROOT, 'tools', 'switch2', 'shaders'))
import ampere_shaders  # noqa: E402


def variants():
    source = open(os.path.join(ROOT, 'src/renderer/fh1_dk_destinos.cpp'), encoding='utf-8').read()

    def text(name):
        return re.search(name + r' = R"\((.*?)\)";', source, re.S).group(1)

    def with_defines(name, **defines):
        glsl = '#version 460\n' + ''.join(f'#define {k} {v}\n' for k, v in defines.items()) + text(name)
        return name + ' ' + ' '.join(f'{k}={v}' for k, v in defines.items()), glsl

    for source_kind, ramp, grading in itertools.product(('', 'EXACTA', 'FXAA', 'NITIDEZ'), (0, 1), (0, 1)):
        yield with_defines('kFsRampa', EXACTA=int(source_kind == 'EXACTA'), GRADUACION=grading,
                           FXAA=int(source_kind == 'FXAA'), NITIDEZ=int(source_kind == 'NITIDEZ'), RAMPA=ramp)
    for ramp, grading in itertools.product((0, 1), (0, 1)):
        yield with_defines('kFsFsrEasu', RAMPA=ramp, GRADUACION=grading, EN_F32=1)
        yield with_defines('kFsFsrRcas', RAMPA=ramp, GRADUACION=grading)


def compile_one(job):
    elf, name, glsl = job
    dksh, log = ampere_shaders.Compiler(elf).compile(ampere_shaders.adapt(glsl.encode()), 4)
    return name, len(dksh) if dksh else 0, log


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--elf', required=True)
    p.add_argument('--jobs', type=int, default=4)
    args = p.parse_args()
    jobs = [(args.elf, name, glsl) for name, glsl in variants()]
    failed = 0
    with multiprocessing.Pool(args.jobs) as pool:
        for name, size, log in pool.imap(compile_one, jobs):
            print(f'{size:6} bytes  {name}' if size else f'FAILED  {name}\n{log}')
            failed += not size
    print(f'{len(jobs)} shaders, {failed} failed')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())

#!/usr/bin/env python3
"""Builds the Switch 2 version of FH1-nx natively on Windows (no WSL).

    python tools/switch2/build.py <step> [...] [options]

Steps, in the order a first build needs them (`all` runs every one):
    sdk         clones FH1-nx's branch of the ReXGlue SDK to --sdk
    generator   builds the code generator (rexglue.exe) with clang and the VS Build Tools
    codegen     translates the game (--game) into generated/, with every post step of tools/codegen_post.sh
    shaders     compiles the shader package (--shaders) for the Switch 2's GPU, on the PC
    configure   configures out/switch2/title
    build       compiles and links out/switch2/title/fh1nx.nro
    package     gathers the NRO and the shader files in out/switch2/sdmc/switch/fh1-nx (the game's own files are not
                copied: see docs/switch2.md)

Paths that depend on the machine are options with an environment variable each (FH1_SW2_<NAME>), see --help. Nothing here
starts two compilers of the game at once, and --jobs is low by default: GCC takes 1-2 GB for each generated unit.
"""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
HERE = ROOT / 'tools' / 'switch2'
OUT = ROOT / 'out' / 'switch2'
SDK_URL = 'https://github.com/KazekiKitten/shiftglue-sdk'
SDK_BRANCH = 'fh1-nx-switch'
STEPS = ['sdk', 'generator', 'codegen', 'shaders', 'configure', 'build', 'package']


def fail(text):
    sys.exit(f'build.py: {text}')


def run(command, **kw):
    print('+ ' + ' '.join(str(c) for c in command), flush=True)
    subprocess.run([str(c) for c in command], check=True, **kw)


def need(path, what):
    if not path or not pathlib.Path(path).exists():
        fail(f'{what} not found: {path or "(not set)"}')
    return pathlib.Path(path).resolve()


def visual_studio(a):
    """The VS Build Tools' folder."""
    if a.vs:
        return need(a.vs, 'Visual Studio (--vs)')
    where = pathlib.Path(os.environ.get('ProgramFiles(x86)', '')) / 'Microsoft Visual Studio/Installer/vswhere.exe'
    out = subprocess.run([need(where, 'vswhere'), '-products', '*', '-latest', '-property', 'installationPath'],
                         check=True, capture_output=True, text=True).stdout.strip()
    return need(out, 'Visual Studio Build Tools')


def cmake_tools(a):
    """cmake and ninja: from PATH, or the ones of the VS Build Tools."""
    cmake, ninja = shutil.which('cmake'), shutil.which('ninja')
    if not cmake or not ninja or 'devkitpro' in cmake.lower():
        base = visual_studio(a) / 'Common7/IDE/CommonExtensions/Microsoft/CMake'
        cmake, ninja = base / 'CMake/bin/cmake.exe', base / 'Ninja/ninja.exe'
    return need(cmake, 'cmake'), need(ninja, 'ninja')


def git_bash():
    git = shutil.which('git')
    for parent in pathlib.Path(git).resolve().parents if git else []:
        if (parent / 'bin/bash.exe').exists():
            return parent / 'bin/bash.exe'
    return need(shutil.which('bash'), 'bash (Git for Windows)')


def step_sdk(a):
    sdk = pathlib.Path(a.sdk)
    if not sdk.exists():
        run(['git', 'clone', '--branch', SDK_BRANCH, SDK_URL, sdk])
    # Outside the clone's `if`: a download that was interrupted is finished; what is there stays as it is.
    run(['git', '-C', sdk, 'submodule', 'update', '--init', '--depth', '1', '--jobs', '8'])
    need(sdk / 'src/core/memory_switch2.cpp', 'the SDK\'s Switch 2 platform code (update the checkout)')
    run([sys.executable, HERE / 'materialize_symlinks.py', sdk])
    if not (sdk / 'thirdparty/FFmpeg/config_switch_aarch64.h').exists():
        run(['git', '-C', sdk / 'thirdparty/FFmpeg', 'apply', '--whitespace=nowarn',
             sdk / 'patches/ffmpeg-0604b46-switch.patch'])


def step_generator(a):
    vs = visual_studio(a)
    cmake, ninja = cmake_tools(a)
    llvm = need(a.llvm, 'LLVM bin folder (--llvm)')
    lines = subprocess.run(f'"{vs / "VC/Auxiliary/Build/vcvars64.bat"}" >nul && set', shell=True, check=True,
                           capture_output=True, text=True).stdout.splitlines()
    env = dict(line.split('=', 1) for line in lines if '=' in line[1:])
    path = next(k for k in env if k.upper() == 'PATH')
    env[path] = os.pathsep.join([str(llvm), str(cmake.parent), str(ninja.parent), env[path]])
    run([cmake, '--preset', 'win-amd64', f'-DCMAKE_C_COMPILER={(llvm / "clang.exe").as_posix()}',
         f'-DCMAKE_CXX_COMPILER={(llvm / "clang++.exe").as_posix()}',
         f'-DPython3_EXECUTABLE={pathlib.Path(sys.executable).as_posix()}'], cwd=a.sdk, env=env)
    run([cmake, '--build', 'out/build/win-amd64', '--config', 'Release', '--target', 'rexglue', '-j', a.jobs],
        cwd=a.sdk, env=env)


def step_codegen(a):
    game = need(a.game, 'extracted game (--game)')
    need(game / 'default.xex', 'the game\'s default.xex')
    config = ROOT / 'config' / 'rexglue'
    text = (config / 'fh1_manifest.toml').read_text(encoding='utf-8')
    local = config / 'fh1_manifest.local.toml'
    try:
        game_path = pathlib.Path(os.path.relpath(game, config))
    except ValueError:  # on another drive
        game_path = game
    local.write_text(text.replace('../../../game_root', game_path.as_posix()),
                     encoding='utf-8', newline='\n')
    for folder in (ROOT / 'generated', ROOT / 'out' / 'r1_proofs'):
        if folder.exists():
            shutil.rmtree(folder)
    (ROOT / 'out' / 'images').mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, REXGLUE_DUMP_IMAGE='out/images/default_image.bin', PYTHONUTF8='1',
               PYTHON=pathlib.Path(sys.executable).as_posix(), FH1_GAME_ROOT=game.as_posix(),
               REXSDK_DIR=pathlib.Path(a.sdk).as_posix())
    env['PATH'] = os.pathsep.join([str(a.llvm or ''), env['PATH']])
    run([pathlib.Path(a.sdk) / 'out/win-amd64/Release/rexglue.exe', '--log-level', 'info', '--log-file',
         'out/codegen.log', 'codegen', 'config/rexglue/fh1_manifest.local.toml'], cwd=ROOT, env=env)
    run([git_bash(), 'tools/codegen_post.sh'], cwd=ROOT, env=env)


def step_shaders(a):
    package = need(pathlib.Path(a.shaders) / 'deko3d_glsl.bin', 'the shader package (--shaders)')
    cxx = need(a.host_cxx, 'a C++ compiler for Windows with zstd, as MSYS2 ucrt64\'s (--host-cxx)')
    gcc = need(pathlib.Path(a.devkitpro) / 'devkitA64/bin', 'devkitA64')
    uam2 = need(a.uam2rt, 'uam2rt (--uam2rt)')
    host, emu = OUT / 'shaders', OUT / 'uam2emu'
    host.mkdir(parents=True, exist_ok=True)
    emu.mkdir(parents=True, exist_ok=True)
    renderer = ROOT / 'src' / 'renderer'
    run([cxx, '-std=c++20', '-O2', f'-I{renderer}', HERE / 'shaders/fh1_variants.cpp', renderer / 'fh1_dk_shaders.cpp',
         '-lzstd', '-static', '-o', host / 'fh1_variants.exe'],
        env=dict(os.environ, PATH=os.pathsep.join([str(cxx.parent), os.environ['PATH']])))
    command = [host / 'fh1_variants.exe', package, host]
    old = pathlib.Path(a.shaders) / 'shadercache_dksh.bin'
    if old.exists():
        command += ['--cache', old]
    run(command)
    cpu = ['-mcpu=cortex-a78c+crypto']
    run([gcc / 'aarch64-none-elf-gcc.exe', *cpu, '-mtp=soft', '-O2', '-fno-builtin', f'-I{uam2 / "include"}', '-c',
         HERE / 'shaders/emu/uam2emu.c', '-o', emu / 'uam2emu.o'])
    run([gcc / 'aarch64-none-elf-g++.exe', *cpu, emu / 'uam2emu.o', '-nostartfiles', '-static', '-no-pie',
         f'-Wl,-T,{(HERE / "shaders/emu/uam2emu.ld").as_posix()}', '-Wl,--gc-sections',
         '-Wl,--undefined=emu_compile,--undefined=emu_start,--undefined=emu_version,--undefined=emu_heap_used',
         uam2 / 'lib/libuam2rt.a', f'-L{pathlib.Path(a.devkitpro) / "portlibs/switch/lib"}', '-lzstd', '-lz',
         '-lstdc++', '-lm', '-lc', '-lgcc', '-o', emu / 'uam2emu.elf'])
    run([sys.executable, HERE / 'shaders/ampere_shaders.py', host / 'tasks.bin', OUT / 'shadercache_ampere.bin',
         '--elf', emu / 'uam2emu.elf', '--jobs', a.shader_jobs])


def step_configure(a):
    cmake, ninja = cmake_tools(a)
    dkp = need(a.devkitpro, 'devkitPro (--devkitpro)')
    need(dkp / 'libounce/switch.specs', 'libounce')
    need(ROOT / 'generated/default/sources.cmake', 'the translated game (step codegen)')
    env = dict(os.environ, DEVKITPRO=dkp.as_posix())
    for name in ('CC', 'CXX', 'CFLAGS', 'CXXFLAGS', 'LDFLAGS'):
        env.pop(name, None)
    run([cmake, '-G', 'Ninja', '-S', ROOT / 'app', '-B', OUT / 'title', '-DCMAKE_BUILD_TYPE=Release',
         f'-DCMAKE_MAKE_PROGRAM={ninja.as_posix()}',
         f'-DCMAKE_TOOLCHAIN_FILE={(HERE / "cmake/switch2-devkitA64.cmake").as_posix()}',
         f'-DDEVKITPRO={dkp.as_posix()}',
         f'-DPython3_EXECUTABLE={pathlib.Path(sys.executable).as_posix()}',
         f'-DPYTHON_EXECUTABLE={pathlib.Path(sys.executable).as_posix()}',  # glslang's older find module
         f'-DREXSDK_DIR={pathlib.Path(a.sdk).as_posix()}',
         f'-DFH1_DRAKO3D_INCLUDE={need(a.drako3d_include, "drako3d headers (--drako3d-include)").as_posix()}',
         f'-DFH1_DRAKO3D_LIBRARY={need(a.drako3d_library, "libdrako3d.a (--drako3d-library)").as_posix()}',
         f'-DFH1_UAM2RT_DIR={need(a.uam2rt, "uam2rt (--uam2rt)").as_posix()}',
         '-DFH1_GUEST_VOLATILE=OFF', '-DFH1_NO_LOOP_BARRIERS=OFF', *a.define], env=env)


def step_build(a):
    cmake, _ = cmake_tools(a)
    env = dict(os.environ, DEVKITPRO=pathlib.Path(a.devkitpro).as_posix())
    run([cmake, '--build', OUT / 'title', '-j', a.jobs, *(['--', '-k', '0'] if a.keep_going else [])], env=env)


def step_package(a):
    folder = OUT / 'sdmc/switch/fh1-nx'
    folder.mkdir(parents=True, exist_ok=True)
    shaders = pathlib.Path(a.shaders)
    for source, name in ((OUT / 'title/fh1nx.nro', 'fh1nx.nro'),
                         (OUT / 'shadercache_ampere.bin', 'shadercache_dksh_sw2.bin'),
                         (shaders / 'deko3d_glsl.bin', 'deko3d_glsl.bin'),
                         (shaders / 'fh1_shaders.nfsspv', 'fh1_shaders.nfsspv')):
        shutil.copy2(need(source, name), folder / name)
        print(f'{folder / name}: {(folder / name).stat().st_size:,} bytes')
    for name in ('LICENSE', 'NOTICE.md', 'TRADEMARK.md'):
        shutil.copy2(ROOT / name, folder / name)
    (folder / 'README.txt').write_text(
        'FH1-nx for the Nintendo Switch 2 (https://github.com/KazekiKitten/fh1-nx), licensed under the GNU GPL v3.\n'
        'Made from your own copy of the game: do not share this folder.\n', encoding='utf-8')
    print('Copy the folder to sdmc:/switch/, and the extracted game to its game_root/ (docs/switch2.md).')


def main():
    e = os.environ.get
    # DEVKITPRO is often /opt/devkitpro (its own MSYS2's path), which is nothing to a Windows program.
    devkitpro = e('DEVKITPRO') if (pathlib.Path(e('DEVKITPRO') or '-') / 'libounce').exists() else 'C:/devkitPro'
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('steps', nargs='+', choices=STEPS + ['all'])
    p.add_argument('--sdk', default=e('FH1_SW2_SDK', str(ROOT.parent / 'sdk-fh1nx')), help='the SDK checkout')
    p.add_argument('--game', default=e('FH1_SW2_GAME', str(ROOT.parent / 'game_root')), help='the extracted disc')
    p.add_argument('--shaders', default=e('FH1_SW2_SHADERS', str(ROOT / 'shaders')),
                   help='folder with deko3d_glsl.bin and fh1_shaders.nfsspv (and the Switch 1 shadercache_dksh.bin)')
    p.add_argument('--devkitpro', default=devkitpro)
    p.add_argument('--uam2rt', default=e('FH1_SW2_UAM2RT'), help='prefix with include/uam2rt.h and lib/libuam2rt.a')
    p.add_argument('--drako3d-include', default=e('FH1_SW2_DRAKO3D_INCLUDE'), help='folder of drako3d.h')
    p.add_argument('--drako3d-library', default=e('FH1_SW2_DRAKO3D_LIBRARY'), help='libdrako3d.a')
    p.add_argument('--llvm', default=e('FH1_SW2_LLVM'), help='bin folder of LLVM 20 for Windows')
    p.add_argument('--host-cxx', default=e('FH1_SW2_HOST_CXX', 'C:/msys64/ucrt64/bin/g++.exe'),
                   help='g++ for Windows with zstd (MSYS2: mingw-w64-ucrt-x86_64-gcc and -zstd), for the shader list')
    p.add_argument('--vs', default=e('FH1_SW2_VS'), help='Visual Studio Build Tools (found with vswhere)')
    p.add_argument('--jobs', type=int, default=6, help='compilers at once (default 6)')
    p.add_argument('--shader-jobs', type=int, default=max(1, (os.cpu_count() or 4) - 4))
    p.add_argument('--keep-going', action='store_true', help='build: go on after an error')
    p.add_argument('-D', dest='define', action='append', default=[], metavar='NAME=VALUE', help='for CMake (configure)')
    a = p.parse_args()
    a.define = ['-D' + d for d in a.define]
    a.sdk = str(pathlib.Path(a.sdk).resolve())
    try:
        for step in STEPS if 'all' in a.steps else a.steps:
            print(f'== {step}', flush=True)
            globals()[f'step_{step}'](a)
    except subprocess.CalledProcessError as error:
        fail(f'failed ({error.returncode}): {error.cmd[0]}')


if __name__ == '__main__':
    main()

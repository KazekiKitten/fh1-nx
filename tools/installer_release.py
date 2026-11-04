#!/usr/bin/env python3
"""Stages a release in the installer page's release/ folder (docs/installer.md): the NRO and the renderer's three
shader files, gzipped as the page downloads them, and their SHA-256 and sizes (uncompressed) in manifest.json.

The shader files must be the ones the NRO was tested with (FILES). fh1nx.toml is app/fh1_switch.toml (what the game
writes on its first start) plus app/fh1_release.toml (the settings the release was tested with). Staging is
local; publishing is the commit and push of the installer repository.

  tools/installer_release.py <fh1nx.nro> [--installer ../fh1-nx-installer]
"""
import argparse
import gzip
import hashlib
import json
import os
import shutil

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# manifest field prefix, file name in the zip, source in this repository
FILES = [
    ('glsl', 'deko3d_glsl.bin', 'out/switch/shaders_p2/deko3d_glsl.bin'),  # banjo-nx's passes (2026-11-04)
    ('library', 'fh1_shaders.nfsspv', 'out/switch/shaders/fh1_shaders.nfsspv'),
    ('dksh', 'shadercache_dksh.bin', 'out/switch/dksh_p2/shadercache_dksh.bin'),
    ('toml', 'fh1nx.toml', 'out/switch/fh1nx.toml'),  # written below; the page adds it to new installs only
]


def write_toml():
    """The first-start settings file plus the settings the release was tested with (app/fh1_release.toml)."""
    with open(os.path.join(ROOT, 'out/switch/fh1nx.toml'), 'w') as out:
        for part in ('app/fh1_switch.toml', 'app/fh1_release.toml'):
            out.write(open(os.path.join(ROOT, part)).read())


def stage(source, release, name):
    """Copies `source` to release/<name>.gz (gzip -9, no name or time stored); returns (sha256, size) of the data."""
    data = open(source, 'rb').read()
    with open(os.path.join(release, name + '.gz'), 'wb') as out:
        with gzip.GzipFile(filename='', mode='wb', compresslevel=9, fileobj=out, mtime=0) as gz:
            gz.write(data)
    return hashlib.sha256(data).hexdigest(), len(data)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('nro')
    ap.add_argument('--installer', default=os.path.join(ROOT, '..', 'fh1-nx-installer'))
    args = ap.parse_args()
    release = os.path.join(args.installer, 'release')
    manifest_path = os.path.join(release, 'manifest.json')
    manifest = json.load(open(manifest_path))
    build = manifest['builds'][0]
    write_toml()

    # The raw NRO stays next to it for serve.py and tests (gitignored); the .gz is what gets published.
    shutil.copyfile(args.nro, os.path.join(release, 'fh1nx.nro'))
    build['nro_sha256'], build['nro_size'] = stage(args.nro, release, 'fh1nx.nro')
    build['nro'], build['nro_gz'] = 'fh1nx.nro', 'fh1nx.nro.gz'
    for prefix, name, source in FILES:
        build[prefix + '_sha256'], build[prefix + '_size'] = stage(os.path.join(ROOT, source), release, name)
        build[prefix + '_gz'] = name + '.gz'
    # Fields of the in-browser shader chain, which the page no longer has.
    for old in ('d3d_programs', 'variants'):
        build.pop(old, None)

    with open(manifest_path, 'w') as f:
        json.dump(manifest, f, indent=2)
        f.write('\n')
    for name in ['fh1nx.nro'] + [n for _, n, _ in FILES]:
        print(f'{name}.gz: {os.path.getsize(os.path.join(release, name + ".gz")):,} bytes')
    print(f'{manifest_path}: updated')


if __name__ == '__main__':
    main()

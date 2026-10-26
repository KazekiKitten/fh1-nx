#!/usr/bin/env python3
"""Gather every file that holds FH1 Xenos shader containers into one folder, for XenosRecomp.

XenosRecomp scans each input file for containers (flags 0x102A11xx), so the files are written whole:
  - media/shaders/**/*.fxobj, copied;
  - the .fxobj members of the media/**/*.zip track archives (method-21 members through Pinyon Shift's
    pinyon_shift_fh1_archive_extract, the others through zipfile);
  - default.xex's decompressed image (the shaders Direct3D and the game compile into the executable).

The sources and the archive handling follow Pinyon Shift's tools/extract-fh1-shader-corpus.py (BSD-3-Clause). The
output is game data: keep it out of the repository (.local/ is ignored).

  python3 tools/fh1_dump_containers.py ../game_root .local/shaders/containers \
      --archive-extractor out/pc/pinyon_shift_fh1_archive_extract
"""

from __future__ import annotations

import argparse
import os
import shutil
import struct
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from zipfile import ZipFile

CONTAINER = struct.Struct(">9I")
FLAGS_MASK = 0xFFFFFF00
FLAGS_MAGIC = 0x102A1100


def count_containers(data: bytes) -> int:
    """The containers XenosRecomp's scan accepts in data (its rule: flags, size in range, two zero fields)."""
    count, offset = 0, 0
    while offset + CONTAINER.size < len(data):
        flags, virtual_size, physical_size, *_, field_1c, field_20 = CONTAINER.unpack_from(data, offset)
        size = virtual_size + physical_size
        if flags & FLAGS_MASK == FLAGS_MAGIC and size <= len(data) - offset and field_1c == 0 and field_20 == 0:
            count += 1
            offset += max(size, 4)
        else:
            offset += 4
    return count


def flat_name(path: str) -> str:
    return path.replace("!/", "__").replace("/", "__")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("game_root", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--archive-extractor", type=Path, required=True)
    args = parser.parse_args()
    game_root, output, extractor = args.game_root.resolve(), args.output.resolve(), args.archive_extractor.resolve()
    output.mkdir(parents=True, exist_ok=True)
    totals = {"files": 0, "containers": 0}

    def keep(name: str, data: bytes) -> None:
        found = count_containers(data)
        if found:
            (output / flat_name(name)).write_bytes(data)
            totals["files"] += 1
            totals["containers"] += found

    for source in sorted((game_root / "media" / "shaders").rglob("*.fxobj")):
        keep(source.relative_to(game_root).as_posix(), source.read_bytes())

    image = output / "default.xex.image"
    result = subprocess.run([extractor, "--xex-image", game_root / "default.xex", image], capture_output=True, text=True)
    if result.returncode:
        raise SystemExit(f"default.xex image: {result.stderr.strip()}")
    data = image.read_bytes()
    image.unlink()
    keep("default.xex.image", data)

    members = []
    for archive in sorted((game_root / "media").rglob("*.zip")):
        with ZipFile(archive) as zipped:
            members += [(archive, m) for m in sorted(zipped.infolist(), key=lambda m: m.filename)
                        if not m.is_dir() and m.filename.lower().endswith(".fxobj")]

    scratch = output / ".members"
    scratch.mkdir(exist_ok=True)

    def read_member(job: tuple[int, Path, object]) -> tuple[str, bytes]:
        index, archive, member = job
        name = f"{archive.relative_to(game_root).as_posix()}!/{member.filename}"
        if member.compress_type != 21:
            with ZipFile(archive) as zipped:
                return name, zipped.read(member)
        target = scratch / f"{index}.fxobj"
        result = subprocess.run([extractor, archive, str(member.header_offset), str(member.compress_size),
                                 str(member.file_size), target], capture_output=True, text=True)
        if result.returncode:
            raise SystemExit(f"{name}: {result.stderr.strip()}")
        data = target.read_bytes()
        target.unlink()
        return name, data

    with ThreadPoolExecutor(min(8, os.cpu_count() or 1)) as pool:
        for name, data in pool.map(read_member, [(i, a, m) for i, (a, m) in enumerate(members)]):
            keep(name, data)
    shutil.rmtree(scratch)

    print(f"{totals['containers']} containers in {totals['files']} files -> {output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

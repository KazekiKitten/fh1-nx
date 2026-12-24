#!/usr/bin/env python3
"""Stage Forza Horizon 1 Title Update 4 (USA 0.0.0.10 + TU4 .xexp patches) and run ShiftGlue codegen.

Usage:
    python3 tools/switch/setup_tu4_codegen.py \
        --game-root /path/to/fh1-usa-game_root \
        --tu4 /path/to/TU4_package_or_extracted_dir \
        [--rexglue /path/to/rexglue] [--dry-run]

Produces:
    .local/game/v4-codegen/     Staged base XEXs + verified TU4 .xexp patches
    generated-v4/{default,speech,xmedia}/  ReXGlue generated C++ trees (when rexglue runs)
"""

from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

FH1_TITLE_ID = 0x4D5309C9
STFS_BLOCK_SIZE = 0x1000
STFS_END_OF_CHAIN = 0xFFFFFF
BLOCKS_PER_HASH_LEVEL = (170, 28900, 4913000)

TU4_PACKAGE_SHA256 = "cc49029a819eb83c75da1d188d15cebdf1cebe9899b9b5b449d6df982dce9112"
TU4_REQUIRED_FILES = {
    "default.xexp": "c086c2ad79f475a9180bf086f398248e2fc8cebc71a2653919aee05e9825686b",
    "media.zip": "dfb31d11bf00153cfc5f3634681a41ea7e2a877d470230a148721ba3ccd5bab3",
    "SpeechFacade_default.xexp": "05b829730dc73a06ba25a1a222f4901a396b909acd4e1e6dda33f90f69264c0c",
    "XMediaFacade_default.xexp": "0ff34006b5bc842066d061d7ce196dc1caf3a27bc83983306af9bd1f96f9bab5",
}
BASE_XEX_FILES = ("default.xex", "SpeechFacade_default.xex", "XMediaFacade_default.xex")


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(1024 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


class StfsReader:
    """Minimal read-only Xbox 360 STFS container reader matching Xenia/ReXGlue StfsContainerDevice."""

    def __init__(self, path: Path) -> None:
        self.path = path
        self._fp = path.open("rb")
        self.file_size = path.stat().st_size
        header = self._read_at(0, 0x1000)
        if len(header) < 0x400:
            raise ValueError(f"{path}: file too small for STFS header")

        magic = header[0:4]
        if magic not in (b"CON ", b"PIRS", b"LIVE"):
            raise ValueError(f"{path}: not an STFS package (magic={magic!r})")

        self.header_size = struct.unpack_from(">I", header, 0x340)[0]
        self.content_type = struct.unpack_from(">I", header, 0x344)[0]
        self.title_id = struct.unpack_from(">I", header, 0x360)[0]
        self.volume_type = struct.unpack_from(">I", header, 0x3A9)[0]
        if self.volume_type != 0:
            raise ValueError(f"{path}: unsupported volume_type={self.volume_type} (expected STFS=0)")

        flags = header[0x37B]
        self.read_only = (flags & 1) != 0
        self.root_active_index = (flags >> 1) & 1
        self.file_table_block_count = struct.unpack_from("<H", header, 0x37C)[0]
        self.file_table_block_number = (
            header[0x37E] | (header[0x37F] << 8) | (header[0x380] << 16)
        )
        self.total_block_count = struct.unpack_from(">I", header, 0x395)[0]

        self.base_offset = (self.header_size + 0xFFF) & ~0xFFF
        if self.base_offset < 0xA000:
            self.base_offset = 0xA000

        bph = 1 if self.read_only else 2
        self.blocks_per_hash_table = bph
        self.block_step = (
            BLOCKS_PER_HASH_LEVEL[0] + bph,
            BLOCKS_PER_HASH_LEVEL[1] + (BLOCKS_PER_HASH_LEVEL[0] + 1) * bph,
        )
        self.table_size_shift = 0 if self.read_only else 1
        self._hash_table_cache: dict[int, bytes] = {}

    def close(self) -> None:
        self._fp.close()

    def __enter__(self) -> "StfsReader":
        return self

    def __exit__(self, *args: object) -> None:
        self.close()

    def _read_at(self, offset: int, size: int) -> bytes:
        self._fp.seek(offset)
        return self._fp.read(size)

    def _data_block_to_backing(self, block_index: int) -> int:
        adj = 0
        if block_index >= BLOCKS_PER_HASH_LEVEL[0]:
            adj += ((block_index // BLOCKS_PER_HASH_LEVEL[0]) + 1) << self.table_size_shift
        if block_index >= BLOCKS_PER_HASH_LEVEL[1]:
            adj += ((block_index // BLOCKS_PER_HASH_LEVEL[1]) + 1) << self.table_size_shift
        return block_index + adj + (1 << self.table_size_shift)

    def _hash_table_offset(self, block_index: int, level: int) -> int:
        if level == 0:
            table_idx = block_index // BLOCKS_PER_HASH_LEVEL[0]
            backing = table_idx * self.block_step[0]
            if self.total_block_count > BLOCKS_PER_HASH_LEVEL[0]:
                backing += 1 << self.table_size_shift
            if self.total_block_count > BLOCKS_PER_HASH_LEVEL[1]:
                backing += 1 << self.table_size_shift
            if table_idx > 0:
                backing += (table_idx // BLOCKS_PER_HASH_LEVEL[0]) << self.table_size_shift
            return self.base_offset + backing * STFS_BLOCK_SIZE
        if level == 1:
            table_idx = block_index // BLOCKS_PER_HASH_LEVEL[1]
            backing = table_idx * self.block_step[1] + self.block_step[0]
            if self.total_block_count > BLOCKS_PER_HASH_LEVEL[1]:
                backing += 1 << self.table_size_shift
            return self.base_offset + backing * STFS_BLOCK_SIZE
        return self.base_offset + self.block_step[1] * STFS_BLOCK_SIZE

    def _read_hash_table(self, offset: int) -> bytes:
        cached = self._hash_table_cache.get(offset)
        if cached is not None:
            return cached
        data = self._read_at(offset, STFS_BLOCK_SIZE)
        self._hash_table_cache[offset] = data
        return data

    def _level0_entry_next_block(self, block_index: int) -> int:
        # Select active copy for read-write packages via parent hash tables.
        l0_offset = self._hash_table_offset(block_index, 0)
        if not self.read_only:
            if self.total_block_count <= BLOCKS_PER_HASH_LEVEL[0]:
                if self.root_active_index:
                    l0_offset += STFS_BLOCK_SIZE
            else:
                l1_offset = self._hash_table_offset(block_index, 1)
                if self.total_block_count <= BLOCKS_PER_HASH_LEVEL[1]:
                    if self.root_active_index:
                        l1_offset += STFS_BLOCK_SIZE
                else:
                    l2_offset = self._hash_table_offset(block_index, 2)
                    if self.root_active_index:
                        l2_offset += STFS_BLOCK_SIZE
                    l2_table = self._read_hash_table(l2_offset)
                    l2_idx = (block_index // BLOCKS_PER_HASH_LEVEL[1]) % BLOCKS_PER_HASH_LEVEL[0]
                    l2_info = struct.unpack_from(">I", l2_table, l2_idx * 24 + 20)[0]
                    if (l2_info >> 30) & 1:
                        l1_offset += STFS_BLOCK_SIZE
                l1_table = self._read_hash_table(l1_offset)
                l1_idx = (block_index // BLOCKS_PER_HASH_LEVEL[0]) % BLOCKS_PER_HASH_LEVEL[0]
                l1_info = struct.unpack_from(">I", l1_table, l1_idx * 24 + 20)[0]
                if (l1_info >> 30) & 1:
                    l0_offset += STFS_BLOCK_SIZE

        l0_table = self._read_hash_table(l0_offset)
        l0_idx = block_index % BLOCKS_PER_HASH_LEVEL[0]
        info_raw = struct.unpack_from(">I", l0_table, l0_idx * 24 + 20)[0]
        return info_raw & 0xFFFFFF

    def _read_chain(self, start_block: int, max_blocks: int, contiguous: bool) -> list[int]:
        chain: list[int] = []
        block = start_block
        for _ in range(max_blocks):
            if block == STFS_END_OF_CHAIN or block >= self.total_block_count:
                break
            chain.append(block)
            if contiguous:
                block += 1
            else:
                block = self._level0_entry_next_block(block)
        return chain

    def extract_all(self, dest_dir: Path) -> list[str]:
        table_blocks = self._read_chain(
            self.file_table_block_number, self.file_table_block_count, contiguous=False
        )
        raw_table = bytearray()
        for blk in table_blocks:
            off = self.base_offset + self._data_block_to_backing(blk) * STFS_BLOCK_SIZE
            raw_table.extend(self._read_at(off, STFS_BLOCK_SIZE))

        entries = []
        for idx in range(0, len(raw_table), 64):
            rec = raw_table[idx : idx + 64]
            if len(rec) < 64 or rec[0] == 0:
                break
            flags = rec[40]
            name_len = flags & 0x3F
            if name_len == 0 or name_len > 40:
                break
            name = rec[:name_len].decode("ascii", errors="replace").strip("\x00")
            contiguous = (flags & 0x40) != 0
            is_dir = (flags & 0x80) != 0
            valid_blocks = rec[41] | (rec[42] << 8) | (rec[43] << 16)
            start_block = rec[47] | (rec[48] << 8) | (rec[49] << 16)
            dir_index = struct.unpack_from(">H", rec, 50)[0]
            length = struct.unpack_from(">I", rec, 52)[0]
            entries.append(
                {
                    "name": name,
                    "contiguous": contiguous,
                    "is_dir": is_dir,
                    "valid_blocks": valid_blocks,
                    "start_block": start_block,
                    "dir_index": dir_index,
                    "length": length,
                }
            )

        def full_rel_path(i: int) -> str:
            parts = []
            cur = i
            seen = set()
            while cur != 0xFFFF and cur < len(entries) and cur not in seen:
                seen.add(cur)
                parts.append(entries[cur]["name"])
                cur = entries[cur]["dir_index"]
            parts.reverse()
            return "/".join(parts)

        extracted: list[str] = []
        for i, ent in enumerate(entries):
            rel = full_rel_path(i)
            out_path = dest_dir / rel
            if ent["is_dir"]:
                out_path.mkdir(parents=True, exist_ok=True)
                continue
            out_path.parent.mkdir(parents=True, exist_ok=True)
            need_blocks = max(ent["valid_blocks"], (ent["length"] + STFS_BLOCK_SIZE - 1) // STFS_BLOCK_SIZE)
            chain = self._read_chain(ent["start_block"], need_blocks, ent["contiguous"])
            remaining = ent["length"]
            with out_path.open("wb") as out_f:
                for blk in chain:
                    if remaining <= 0:
                        break
                    off = self.base_offset + self._data_block_to_backing(blk) * STFS_BLOCK_SIZE
                    chunk = self._read_at(off, min(STFS_BLOCK_SIZE, remaining))
                    out_f.write(chunk)
                    remaining -= len(chunk)
            if remaining != 0:
                raise RuntimeError(f"Short STFS read for {rel}: {remaining} bytes missing")
            extracted.append(rel)
        return extracted


def find_file_case_insensitive(root: Path, rel: str) -> Path | None:
    cur = root
    for part in rel.split("/"):
        direct = cur / part
        if direct.exists():
            cur = direct
            continue
        if not cur.is_dir():
            return None
        lower = part.lower()
        match = next((p for p in cur.iterdir() if p.name.lower() == lower), None)
        if match is None:
            return None
        cur = match
    return cur if cur.is_file() else None


def find_rexglue(explicit: str | None, repo_root: Path) -> Path | None:
    if explicit:
        p = Path(explicit).expanduser().resolve()
        return p if p.is_file() else None
    candidates = [
        repo_root.parent / "sdk-fh1nx" / "out" / "linux-amd64" / "Release" / "rexglue",
        repo_root.parent / "sdk-pinyon" / "out" / "linux-amd64" / "Release" / "rexglue",
        repo_root.parent / "pinyon-shift" / "out" / "build" / "linux-release" / "rexglue",
        repo_root.parent / "pinyon-shift" / ".local" / "bin" / "rexglue",
        repo_root.parent / "sdk-fh1nx" / "out" / "build" / "linux-release" / "rexglue",
    ]
    for c in candidates:
        if c.is_file():
            return c
    which = shutil.which("rexglue")
    return Path(which) if which else None


def extract_tu4_from_zip(zip_path: Path, pkg_dest: Path) -> Path:
    """Locate the canonical USA/World TU4 STFS package inside a .zip archive and extract it."""
    with zipfile.ZipFile(zip_path, "r") as zf:
        fallback_entry: str | None = None
        chosen_entry: str | None = None
        for info in zf.infolist():
            if info.is_dir() or info.file_size < 0xA000:
                continue
            with zf.open(info, "r") as member:
                magic = member.read(4)
                if magic not in (b"CON ", b"PIRS", b"LIVE"):
                    continue
                h = hashlib.sha256(magic)
                while True:
                    chunk = member.read(1024 * 1024)
                    if not chunk:
                        break
                    h.update(chunk)
                digest = h.hexdigest()
                if digest == TU4_PACKAGE_SHA256:
                    chosen_entry = info.filename
                    break
                if fallback_entry is None:
                    fallback_entry = info.filename
        target = chosen_entry or fallback_entry
        if not target:
            raise ValueError(f"{zip_path}: no Xbox 360 STFS package found inside zip archive")
        pkg_dest.parent.mkdir(parents=True, exist_ok=True)
        with zf.open(target, "r") as src, pkg_dest.open("wb") as dst:
            shutil.copyfileobj(src, dst, length=1024 * 1024)
        print(f"Selected '{target}' from {zip_path.name} -> {pkg_dest}")
        return pkg_dest


def write_patched_headers(repo_root: Path, stage_dir: Path) -> None:
    """The program headers as TU4 leaves them, for tools/codegen_post.sh --tu4 (see tools/switch/tu4_header.cpp)."""
    sdk = Path(os.environ.get("REXSDK_DIR") or repo_root.parent / "sdk-fh1nx")
    mspack = sdk / "thirdparty" / "libmspack" / "libmspack" / "mspack"
    build = repo_root / "out" / "tmp"
    build.mkdir(parents=True, exist_ok=True)
    subprocess.run(["gcc", "-c", "-O1", "-w", "-DHAVE_INTTYPES_H=1", "-DHAVE_STRING_H=1", f"-I{mspack}",
                    str(mspack / "lzxd.c"), "-o", str(build / "lzxd.o")], check=True)
    subprocess.run(["g++", "-std=c++20", "-O1", "-fpermissive", f"-I{mspack}",
                    str(repo_root / "tools" / "switch" / "tu4_header.cpp"), str(build / "lzxd.o"),
                    "-o", str(build / "tu4_header")], check=True)
    patched = stage_dir / "patched"
    patched.mkdir(exist_ok=True)
    for xex in BASE_XEX_FILES:
        subprocess.run([str(build / "tu4_header"), str(stage_dir / xex), str(stage_dir / (xex + "p")),
                        str(patched / xex)], check=True)
    print(f"Wrote TU4's program headers in {patched}")


def main() -> int:
    parser = argparse.ArgumentParser(description="Stage FH1 Title Update 4 inputs and run ShiftGlue codegen.")
    parser.add_argument("--game-root", required=True, type=Path, help="Extracted FH1 USA 0.0.0.10 game_root directory")
    parser.add_argument("--tu4", required=True, type=Path, help="Raw TU4 STFS package, .zip archive, or extracted TU4 directory")
    parser.add_argument("--rexglue", default=None, help="Path to ShiftGlue rexglue binary")
    parser.add_argument("--ignore-stamp", action="store_true", help="Pass --ignore-stamp to rexglue codegen")
    parser.add_argument("--dry-run", action="store_true", help="Stage and verify inputs without running rexglue")
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parents[2]
    game_root = args.game_root.expanduser().resolve()
    tu4_input = args.tu4.expanduser().resolve()
    stage_dir = repo_root / ".local" / "game" / "v4-codegen"
    tu4_extract_dir = repo_root / ".local" / "game" / "title-update-v4"
    tu4_pkg_cache = repo_root / ".local" / "game" / "tu4_package.stfs"
    manifest_path = repo_root / "config" / "rexglue" / "fh1_v4_manifest.toml"
    codegen_log = repo_root / "out" / "codegen-v4.log"
    images_dir = repo_root / "out" / "images-v4"

    # 1. Verify base game XEXs exist
    base_xex_paths: dict[str, Path] = {}
    for xex in BASE_XEX_FILES:
        found = find_file_case_insensitive(game_root, xex)
        if not found:
            print(f"ERROR: missing base game file '{xex}' in {game_root}", file=sys.stderr)
            return 1
        base_xex_paths[xex] = found

    # 2. Extract TU4 STFS package if given a zip/file, or inspect directory
    if tu4_input.is_file():
        stfs_path = tu4_input
        if zipfile.is_zipfile(tu4_input):
            stfs_path = extract_tu4_from_zip(tu4_input, tu4_pkg_cache)
        pkg_hash = sha256_file(stfs_path)
        print(f"TU4 package SHA-256: {pkg_hash}")
        if pkg_hash != TU4_PACKAGE_SHA256:
            print(
                f"WARNING: TU4 package SHA-256 differs from canonical Xbox Live TU4 ({TU4_PACKAGE_SHA256}); "
                "verifying extracted files...",
                file=sys.stderr,
            )
        if tu4_extract_dir.exists():
            shutil.rmtree(tu4_extract_dir)
        tu4_extract_dir.mkdir(parents=True, exist_ok=True)
        with StfsReader(stfs_path) as stfs:
            if stfs.title_id != FH1_TITLE_ID:
                print(
                    f"ERROR: STFS package Title ID is 0x{stfs.title_id:08X}, expected FH1 0x{FH1_TITLE_ID:08X}",
                    file=sys.stderr,
                )
                return 1
            extracted = stfs.extract_all(tu4_extract_dir)
            print(f"Extracted {len(extracted)} file(s) from TU4 STFS into {tu4_extract_dir}")
        tu4_dir = tu4_extract_dir
    elif tu4_input.is_dir():
        tu4_dir = tu4_input
    else:
        print(f"ERROR: --tu4 path does not exist: {tu4_input}", file=sys.stderr)
        return 1

    # 3. Verify all 4 canonical TU4 files
    verified_tu4: dict[str, Path] = {}
    for rel, expected_sha in TU4_REQUIRED_FILES.items():
        found = find_file_case_insensitive(tu4_dir, rel)
        if not found:
            print(f"ERROR: missing required TU4 file '{rel}' in {tu4_dir}", file=sys.stderr)
            return 1
        actual_sha = sha256_file(found)
        if actual_sha != expected_sha:
            print(
                f"ERROR: SHA-256 mismatch for TU4 '{rel}':\n"
                f"  actual:   {actual_sha}\n"
                f"  expected: {expected_sha}",
                file=sys.stderr,
            )
            return 1
        verified_tu4[rel] = found
        print(f"Verified TU4 {rel} ({actual_sha[:12]}...)")

    # 4. Stage .local/game/v4-codegen/
    stage_dir.mkdir(parents=True, exist_ok=True)
    for xex, src in base_xex_paths.items():
        dst = stage_dir / xex
        shutil.copy2(src, dst)
    for rel, src in verified_tu4.items():
        dst = stage_dir / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, dst)
    print(f"Staged TU4 codegen inputs in {stage_dir}")
    write_patched_headers(repo_root, stage_dir)

    # 5. Run or print ShiftGlue rexglue codegen
    rexglue = find_rexglue(args.rexglue, repo_root)
    cmd = [
        str(rexglue) if rexglue else "rexglue",
        "--log-level",
        "info",
        "--log-file",
        str(codegen_log),
        "codegen",
    ]
    if args.ignore_stamp:
        cmd.append("--ignore-stamp")
    cmd.extend([str(manifest_path), "--xex_apply_patches=true"])
    print("Codegen command:")
    print("  " + " ".join(cmd))

    if args.dry_run:
        print("Dry run complete.")
        return 0
    if not rexglue:
        print(
            "NOTE: 'rexglue' binary not found automatically. Run the command above with your ShiftGlue "
            "rexglue executable, then tools/codegen_post.sh --tu4 and tools/switch/build_title_v4.sh.",
            file=sys.stderr,
        )
        return 0

    codegen_log.parent.mkdir(parents=True, exist_ok=True)
    if codegen_log.exists():
        codegen_log.unlink()
    images_dir.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env["REXGLUE_DUMP_IMAGE"] = str(images_dir / "default_image.bin")
    subprocess.run(cmd, cwd=str(repo_root), env=env, check=True)

    verifier = repo_root.parent / "pinyon-shift" / "tools" / "verify-codegen-log.py"
    allowlist = repo_root / "config" / "rexglue" / "accepted-codegen-warnings-v4.json"
    if verifier.is_file() and allowlist.is_file() and codegen_log.is_file():
        print("Verifying codegen log against accepted-codegen-warnings-v4.json...")
        subprocess.run(
            [sys.executable, str(verifier), str(codegen_log), "--allowlist", str(allowlist)],
            cwd=str(repo_root),
            check=True,
        )

    print("Title Update 4 codegen complete -> generated-v4/{default,speech,xmedia}")
    print("Next steps: tools/codegen_post.sh --tu4, then tools/switch/build_title_v4.sh")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

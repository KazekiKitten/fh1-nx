#!/usr/bin/env python3
"""Replaces the symlinks git checked out as text files (Windows without symlink rights) with copies of their targets.

    python tools/switch2/materialize_symlinks.py <git checkout> [...]

Goes into submodules too. A file is only replaced while it still holds the link text git stored, so running it again
does nothing.
"""
import pathlib
import shutil
import subprocess
import sys


def git(root, *args):
    return subprocess.run(["git", "-C", str(root), *args], check=True, capture_output=True).stdout


def links(root):
    for entry in git(root, "ls-files", "-s", "-z").split(b"\0"):
        if not entry:
            continue
        meta, name = entry.split(b"\t", 1)
        mode, blob, _ = meta.split()
        path = root / name.decode()
        if mode == b"120000":
            yield path, git(root, "cat-file", "blob", blob.decode())
        elif mode == b"160000" and (path / ".git").exists():
            yield from links(path)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    for argument in sys.argv[1:]:
        pending = [(p, t) for p, t in links(pathlib.Path(argument).resolve())
                   if p.is_file() and not p.is_symlink() and p.read_bytes() == t]
        done = 0
        # A link may point at another link: repeat until nothing more resolves.
        while pending:
            left = []
            waiting = {p.resolve() for p, _ in pending}
            for path, text in pending:
                target = (path.parent / text.decode()).resolve()
                if target in waiting:
                    left.append((path, text))
                    continue
                if target.is_dir():
                    path.unlink()
                    shutil.copytree(target, path)
                elif target.is_file():
                    shutil.copyfile(target, path)
                else:
                    print(f"  no target: {path} -> {text.decode()}")
                    continue
                done += 1
            if len(left) == len(pending):
                break
            pending = left
        print(f"{argument}: {done} symlinks replaced with copies")


if __name__ == "__main__":
    main()

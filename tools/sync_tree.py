#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Synchronizes vendored game trees into .work/games without requiring git.

Subcommands:
  sync <src> <dst>                 Copy files from <src> to <dst>, updating only
                                   files whose bytes or mode differ (preserves
                                   mtimes and build outputs in <dst>).
  restore <src> <dst> <path>...    Restore specific relative files or directories
                                   in <dst> back to their pristine state in <src>
                                   (for directories, removes extra files inside).
  hash <src>                       Print a deterministic SHA-256 of all files in <src>.
"""
import hashlib
import os
import shutil
import stat
import sys
from pathlib import Path


def copy_if_changed(src: Path, dst: Path) -> bool:
    dst.parent.mkdir(parents=True, exist_ok=True)
    data = src.read_bytes()
    mode = stat.S_IMODE(src.stat().st_mode)
    # Restore execute bits on shell/shebang scripts even when a source archive was unpacked on Windows.
    if src.suffix == ".sh" or data.startswith(b"#!"):
        mode |= 0o111
    if dst.exists() and not dst.is_symlink():
        if dst.read_bytes() == data:
            if stat.S_IMODE(dst.stat().st_mode) != mode:
                os.chmod(dst, mode)
            return False
    elif dst.is_symlink():
        dst.unlink()
    dst.write_bytes(data)
    os.chmod(dst, mode)
    return True


SKIP_DIRS = {".git", ".work", "build", "dist", "work", "Game", "Packages", "__pycache__", ".claude"}


def cmd_sync(src: Path, dst: Path) -> None:
    dst.mkdir(parents=True, exist_ok=True)
    for root, dirs, files in os.walk(src):
        dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS)
        files.sort()
        rel_root = Path(root).relative_to(src)
        (dst / rel_root).mkdir(parents=True, exist_ok=True)
        for name in files:
            p = Path(root) / name
            if p.is_symlink():
                continue
            copy_if_changed(p, dst / rel_root / name)


def cmd_restore(src: Path, dst: Path, rels: list[str]) -> None:
    for rel in rels:
        s = src / rel
        d = dst / rel
        if not s.exists():
            if d.is_dir() and not d.is_symlink():
                shutil.rmtree(d)
            elif d.exists() or d.is_symlink():
                d.unlink()
            continue
        if s.is_dir():
            expected = set()
            for root, dirs, files in os.walk(s):
                dirs.sort()
                files.sort()
                rel_sub = Path(root).relative_to(s)
                (d / rel_sub).mkdir(parents=True, exist_ok=True)
                for name in files:
                    rel_file = rel_sub / name
                    expected.add(rel_file)
                    copy_if_changed(Path(root) / name, d / rel_file)
            if d.is_dir():
                for existing in sorted(d.rglob("*"), reverse=True):
                    rel_e = existing.relative_to(d)
                    if existing.is_file() or existing.is_symlink():
                        if rel_e not in expected:
                            existing.unlink()
                    elif existing.is_dir():
                        if not any(existing.iterdir()) and not (s / rel_e).is_dir():
                            existing.rmdir()
        else:
            copy_if_changed(s, d)


def cmd_hash(src: Path) -> None:
    h = hashlib.sha256()
    for root, dirs, files in os.walk(src):
        dirs.sort()
        files.sort()
        for name in files:
            p = Path(root) / name
            rel = p.relative_to(src).as_posix()
            h.update(rel.encode("utf-8") + b"\0")
            h.update(p.read_bytes() + b"\0")
    print(h.hexdigest())


def main() -> int:
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    cmd = sys.argv[1]
    if cmd == "sync" and len(sys.argv) == 4:
        cmd_sync(Path(sys.argv[2]), Path(sys.argv[3]))
    elif cmd == "restore" and len(sys.argv) >= 5:
        cmd_restore(Path(sys.argv[2]), Path(sys.argv[3]), sys.argv[4:])
    elif cmd == "hash" and len(sys.argv) == 3:
        cmd_hash(Path(sys.argv[2]))
    else:
        sys.exit(__doc__)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

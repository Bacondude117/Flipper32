#!/usr/bin/env python3
"""Write sdcard/files.txt, the manifest for the on-device SD sync.

One line per file: <sha256hex> <size> <relpath>

The device compares each entry with its SD card and downloads only new or
changed files. CI publishes sdcard/ to
https://bacondude117.github.io/Flipper32/release/sd/latest/
so apps/foo.fap is fetched from .../sd/latest/apps/foo.fap.
"""

import hashlib
import os
import sys
from pathlib import Path

SDCARD_DIR = Path(__file__).resolve().parent / "sdcard"
MANIFEST_NAME = "files.txt"

# Diese Einträge gehören nicht auf die SD-Karte / sind Build-Artefakte.
EXCLUDE_NAMES = {".DS_Store", MANIFEST_NAME, "Thumbs.db"}


def sha256_of(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def main() -> int:
    if not SDCARD_DIR.is_dir():
        print(f"error: {SDCARD_DIR} not found", file=sys.stderr)
        return 1

    entries = []
    for root, dirs, files in os.walk(SDCARD_DIR):
        dirs.sort()
        for name in sorted(files):
            if name in EXCLUDE_NAMES:
                continue
            full = Path(root) / name
            if not full.is_file() or full.is_symlink():
                continue
            rel = full.relative_to(SDCARD_DIR).as_posix()
            entries.append((rel, full.stat().st_size, sha256_of(full)))

    entries.sort(key=lambda e: e[0])

    manifest = SDCARD_DIR / MANIFEST_NAME
    with manifest.open("w", encoding="utf-8", newline="\n") as out:
        for rel, size, digest in entries:
            out.write(f"{digest} {size} {rel}\n")

    print(f"{manifest}: {len(entries)} files")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

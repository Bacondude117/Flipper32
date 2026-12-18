#!/usr/bin/env python3
"""Fail if a firmware ELF links an ESP-IDF legacy driver together with its
replacement. ESP-IDF then calls abort() from a constructor at boot, before the
display is up, so the device shows a black screen.

Usage: check_driver_conflicts.py <elf> [<elf> ...]   (needs IDF_PATH and nm)
"""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

CHECK_RE = re.compile(
    r"__attribute__\(\(constructor\)\)\s*(?:static\s+)?void\s+(\w+)\s*\(void\)\s*\{(.*?)\n\}",
    re.S,
)
CHECK_RE_ALT = re.compile(
    r"static\s+__attribute__\(\(constructor\)\)\s+void\s+(\w+)\s*\(void\)\s*\{(.*?)\n\}", re.S
)
WEAK_RE = re.compile(r"extern\s+__attribute__\(\(weak\)\)[^;]*?\b(\w+)\s*\(")


def conflict_checks(idf_path):
    """(constructor, weak symbol) pairs from every IDF source with a CONFLICT! abort."""
    pairs = set()
    for src in Path(idf_path, "components").rglob("*.c"):
        if "test_apps" in src.parts:
            continue
        text = src.read_text(errors="ignore")
        if "CONFLICT!" not in text:
            continue
        for regex in (CHECK_RE, CHECK_RE_ALT):
            for name, body in regex.findall(text):
                if "CONFLICT!" not in body:
                    continue
                for weak in WEAK_RE.findall(body):
                    pairs.add((name, weak))
    return sorted(pairs)


def find_nm():
    for nm in ("xtensa-esp32s3-elf-nm", "riscv32-esp-elf-nm", "xtensa-esp32-elf-nm"):
        if shutil.which(nm):
            yield nm


def defined_symbols(elf):
    last_err = ""
    for nm in find_nm():
        r = subprocess.run([nm, "--defined-only", elf], capture_output=True, text=True)
        if r.returncode == 0:
            return {line.split()[-1] for line in r.stdout.splitlines() if line.split()}
        last_err = r.stderr
    raise SystemExit(f"cannot read symbols of {elf}: {last_err or 'no nm found'}")


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    idf = os.environ.get("IDF_PATH")
    if not idf:
        print("IDF_PATH is not set")
        return 2
    pairs = conflict_checks(idf)
    if not pairs:
        print("no conflict checks found in ESP-IDF sources; parser needs updating")
        return 2
    failed = False
    for elf in argv[1:]:
        syms = defined_symbols(elf)
        hits = [(c, w) for c, w in pairs if c in syms and w in syms]
        for check, weak in hits:
            print(f"{elf}: {check} aborts at boot because {weak} (new driver) is linked")
        failed |= bool(hits)
        if not hits:
            print(f"{elf}: no legacy/new driver conflicts ({len(pairs)} checks)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

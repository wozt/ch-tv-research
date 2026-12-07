#!/usr/bin/env python3
"""Read-only ELF dependency and C++ symbol inventory helper.

The helper deliberately delegates ELF parsing to the host's readelf and
c++filt programs.  It never loads an input shared object, so it is suitable
for investigating extracted firmware libraries on the analysis workstation.
"""

from __future__ import annotations

import argparse
import hashlib
import re
import subprocess
import sys
from pathlib import Path
from typing import Iterable


_DYNAMIC_RE = re.compile(r"\((NEEDED|RPATH|RUNPATH)\).*?\[(.*?)\]")
_SYMBOL_ROW_RE = re.compile(
    r"^\s*\d+:\s+[0-9A-Fa-f]+\s+\d+\s+\S+\s+\S+\s+\S+\s+\S+\s+(.*\S)\s*$"
)


def parse_dynamic(text: str) -> dict[str, list[str]]:
    """Return the dependency search metadata from `readelf -dW` output."""
    result = {"NEEDED": [], "RPATH": [], "RUNPATH": []}
    for kind, value in _DYNAMIC_RE.findall(text):
        result[kind].append(value)
    return result


def command(*args: str) -> str:
    return subprocess.check_output(args, text=True, stderr=subprocess.STDOUT)


def demangle_symbols(path: Path) -> list[str]:
    raw = command("readelf", "-WsW", str(path))
    demangled = subprocess.run(
        ["c++filt", "-n"], input=raw, text=True, check=True,
        stdout=subprocess.PIPE,
    ).stdout
    return demangled.splitlines()


def symbol_identity(row: str) -> str | None:
    """Return the demangled symbol name without readelf's volatile columns.

    `readelf -WsW` prefixes every symbol with an index, virtual address, and
    section metadata.  Those fields differ between otherwise ABI-identical
    libraries, so they must not be used when comparing exported/imported
    names.  The remaining text is deliberately retained verbatim: overloaded
    C++ signatures are part of the identity.
    """
    match = _SYMBOL_ROW_RE.match(row)
    return match.group(1) if match else None


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def print_inventory(path: Path, match: str | None) -> set[str]:
    dynamic = parse_dynamic(command("readelf", "-dW", str(path)))
    print(f"FILE {path}")
    print(f"SHA256 {sha256(path)}")
    for key in ("NEEDED", "RPATH", "RUNPATH"):
        for value in dynamic[key]:
            print(f"{key} {value}")
    symbols = demangle_symbols(path)
    selected = [line for line in symbols if match and match.lower() in line.lower()]
    for line in selected:
        print(f"SYMBOL {line.strip()}")
    return {identity for line in selected if (identity := symbol_identity(line))}


def main(argv: Iterable[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    parser.add_argument("--match", help="case-insensitive substring in demangled symbol rows")
    parser.add_argument("--compare", type=Path, help="print matching symbol rows shared with this ELF")
    args = parser.parse_args(argv)
    if not args.library.is_file():
        parser.error(f"not a regular file: {args.library}")
    left = print_inventory(args.library, args.match)
    if args.compare:
        if not args.compare.is_file():
            parser.error(f"not a regular file: {args.compare}")
        right = print_inventory(args.compare, args.match)
        for identity in sorted(left & right):
            print(f"COMMON {identity}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

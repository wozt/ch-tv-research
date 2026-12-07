#!/usr/bin/env python3
"""Inventory relocatable CMA pool API references in ELF files.

This is a static-analysis aid: it never loads a target executable and it
never connects to a device.  An imported symbol alone is deliberately not
reported as a call.  Relocations are classified as direct branch calls or
address-table references; the latter need disassembly before they can be
called live code.

The input may be an ELF file, a directory tree, or a tar/tar.gz rootfs image.
Only ELF members are extracted to a temporary file for ``readelf``.  Results
are TSV so a target-derived rootfs is not accidentally added to the project.
"""

import argparse
import os
import pathlib
import subprocess
import sys
import tarfile
import tempfile


API_NAMES = (
    "MApi_CMA_Pool_Init",
    "MApi_CMA_Pool_GetMem",
    "MApi_CMA_Pool_PutMem",
    "MApi_CMA_Pool_Release",
)
DIRECT_RELOCATIONS = (
    "CALL", "JUMP24", "JUMP_SLOT", "PLT32", "CALL26",
)


def elf_bytes(path):
    try:
        with open(path, "rb") as source:
            return source.read(4) == b"\x7fELF"
    except OSError:
        return False


def readelf(path, option):
    result = subprocess.run(
        ["readelf", option, path], text=True, stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL, check=False)
    return result.stdout if result.returncode == 0 else ""


def symbol_status(symbol_text, api):
    defined = False
    imported = False
    for line in symbol_text.splitlines():
        if not line.rstrip().endswith(api):
            continue
        fields = line.split()
        if len(fields) >= 7 and fields[-2] == "UND":
            imported = True
        else:
            defined = True
    if defined and imported:
        return "defined-and-imported"
    if defined:
        return "defined-wrapper"
    if imported:
        return "import-only"
    return "absent"


def classify_relocation(line):
    fields = line.split()
    if len(fields) < 3:
        return "unknown"
    relocation = fields[2]
    if any(token in relocation for token in DIRECT_RELOCATIONS):
        return "direct-call"
    if "ABS" in relocation or "GLOB_DAT" in relocation:
        return "address-reference"
    return "other-reference"


def inspect_elf(path, label):
    symbols = readelf(path, "-Ws")
    relocations = readelf(path, "-rW")
    for api in API_NAMES:
        status = symbol_status(symbols, api)
        matching = [line for line in relocations.splitlines() if api in line]
        if not matching:
            if status != "absent":
                yield label, api, status, "no-relocation", ""
            continue
        for line in matching:
            fields = line.split()
            offset = fields[0] if fields else "?"
            relocation = fields[2] if len(fields) >= 3 else "?"
            yield label, api, status, classify_relocation(line), f"{offset}:{relocation}"


def archive_members(path):
    with tarfile.open(path, "r:*") as archive:
        for member in archive:
            if not member.isfile() or member.size < 4:
                continue
            stream = archive.extractfile(member)
            if stream is None:
                continue
            prefix = stream.read(4)
            if prefix != b"\x7fELF":
                continue
            rest = stream.read()
            with tempfile.NamedTemporaryFile(prefix="cma-elf-", delete=False) as temp:
                temp.write(prefix)
                temp.write(rest)
                temp_name = temp.name
            try:
                yield from inspect_elf(temp_name, f"{path}!{member.name}")
            finally:
                os.unlink(temp_name)


def path_entries(path):
    if os.path.isdir(path):
        for base, directories, filenames in os.walk(path):
            directories.sort()
            for name in sorted(filenames):
                candidate = os.path.join(base, name)
                if elf_bytes(candidate):
                    yield from inspect_elf(candidate, candidate)
        return
    if tarfile.is_tarfile(path):
        yield from archive_members(path)
        return
    if elf_bytes(path):
        yield from inspect_elf(path, path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", help="ELF, directory, or tar archive")
    args = parser.parse_args()
    print("path\tapi\tsymbol-status\treference-kind\trelocation")
    found = 0
    for raw_path in args.paths:
        path = os.path.abspath(raw_path)
        if not os.path.exists(path):
            print(f"inventory_cma_calls: not found: {raw_path}", file=sys.stderr)
            return 2
        for entry in path_entries(path):
            print("\t".join(entry))
            found += 1
    print(f"# records={found}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Inventory selected allocator API references in ELF files.

This is a static-analysis aid: it never loads a target executable and it
never connects to a device. An imported symbol alone is deliberately not
reported as a call. Relocations are classified as branch relocation, PLT
linkage, or address-table reference. None proves execution; indirect and
dynamic resolution require separate disassembly/runtime evidence.

The input may be an ELF file, a directory tree, or a tar/tar.gz rootfs image.
Only ELF members are extracted to a temporary file for ``readelf``.  Results
are TSV so a target-derived rootfs is not accidentally added to the project.
"""

import argparse
import os
import subprocess
import sys
import tarfile
import tempfile


API_GROUPS = {
    "cma": (
        "MApi_CMA_Pool_Init", "MApi_CMA_Pool_GetMem", "MApi_CMA_Pool_PutMem",
        "MApi_CMA_Pool_Release",
    ),
    "mma": (
        "MsOS_MMA_Init", "MsOS_MMA_Alloc", "MsOS_MMA_Sec_Alloc", "MsOS_MMA_map",
        "MsOS_MMA_getinfo", "MsOS_MMA_unmap", "MsOS_MMA_free", "MsOS_MMA_Exit",
        "MsOS_MMA_Reserve_Iova", "MsOS_MMA_Free_Iova_Space", "MsOS_MMA_flush",
        "MsOS_MMA_getfd", "MsOS_MMA_putfd", "MsOS_MMA_Pipeid_Alloc",
        "MsOS_MMA_Pipeid_Release", "MsOS_MMA_Sec_AuthorizeFromPipeConfig",
        "MsOS_MMA_Sec_Unauthorize",
        "mma_alloc", "mma_alloc_sec", "mma_alloc_v2", "mma_free", "mma_map",
        "mma_unmap", "mma_flush", "mma_query_buf_tag", "mma_get_heapinfo",
        "mma_reserve_iova_space", "mma_free_iova_space", "mma_get_meminfo",
        "mma_get_pipeid", "mma_buffer_authorize", "mma_buffer_unauthorize",
        "mma_export_globalname", "mma_import_globalname", "mma_globalname_query",
    ),
    "dma-buf": (
        "dma_buf_get", "dma_buf_put", "dma_buf_attach", "dma_buf_detach",
        "dma_buf_map_attachment", "dma_buf_unmap_attachment", "dma_buf_begin_cpu_access",
        "dma_buf_end_cpu_access",
    ),
    "ion": (
        "ion_alloc", "ion_import_dma_buf", "ion_import_dma_buf_fd", "ion_share_dma_buf",
        "ion_share_dma_buf_fd",
    ),
}
BRANCH_RELOCATIONS = ("CALL", "JUMP24", "PLT32", "CALL26")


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
    if "JUMP_SLOT" in relocation:
        return "plt-linkage"
    if any(token in relocation for token in BRANCH_RELOCATIONS):
        return "branch-relocation"
    if "ABS" in relocation or "GLOB_DAT" in relocation:
        return "address-reference"
    return "other-reference"


def inspect_elf(path, label, api_names):
    symbols = readelf(path, "-Ws")
    relocations = readelf(path, "-rW")
    for api in api_names:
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
            # Some stripped kernel modules retain relocation names but omit the
            # corresponding entry from the symbol table emitted by readelf.
            # Preserve that evidence instead of falsely reporting it absent.
            observed_status = "relocation-only" if status == "absent" else status
            yield label, api, observed_status, classify_relocation(line), f"{offset}:{relocation}"


def archive_members(path, api_names):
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
                yield from inspect_elf(temp_name, f"{path}!{member.name}", api_names)
            finally:
                os.unlink(temp_name)


def path_entries(path, api_names):
    if os.path.isdir(path):
        for base, directories, filenames in os.walk(path):
            directories.sort()
            for name in sorted(filenames):
                candidate = os.path.join(base, name)
                if elf_bytes(candidate):
                    yield from inspect_elf(candidate, candidate, api_names)
        return
    if tarfile.is_tarfile(path):
        yield from archive_members(path, api_names)
        return
    if elf_bytes(path):
        yield from inspect_elf(path, path, api_names)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--group", action="append", choices=sorted(API_GROUPS),
                        help="API group to inventory (repeatable; default: cma)")
    parser.add_argument("--symbol", action="append", default=[],
                        help="additional exact symbol to inventory (repeatable)")
    parser.add_argument("paths", nargs="+", help="ELF, directory, or tar archive")
    args = parser.parse_args()
    groups = args.group or ["cma"]
    api_names = tuple(dict.fromkeys(
        [api for group in groups for api in API_GROUPS[group]] + args.symbol))
    print("path\tapi\tsymbol-status\treference-kind\trelocation")
    found = 0
    for raw_path in args.paths:
        path = os.path.abspath(raw_path)
        if not os.path.exists(path):
            print(f"inventory_cma_calls: not found: {raw_path}", file=sys.stderr)
            return 2
        for entry in path_entries(path, api_names):
            print("\t".join(entry))
            found += 1
    print(f"# records={found}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())

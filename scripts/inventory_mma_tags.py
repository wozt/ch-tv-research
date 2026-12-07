#!/usr/bin/env python3
"""Inventory literal MMA buffer-tag occurrences without loading binaries.

This utility is intentionally narrow.  It reports literal byte offsets only;
an occurrence is neither an allocation nor a cross-reference.  Use it with
``inventory_cma_calls.py`` and a disassembler before drawing a call-graph
conclusion.  It accepts regular files, directory trees, and tar archives.
"""

import argparse
import os
import sys
import tarfile


DEFAULT_TAGS = ("vdec_fb", "vdec_es")
CHUNK_SIZE = 1024 * 1024


def artifact_kind(prefix, name):
    if prefix.startswith(b"\x7fELF"):
        return "elf"
    if b"\x00" not in prefix:
        return "text"
    if name.endswith((".dtb", ".dtbo")):
        return "device-tree-binary"
    return "binary"


def scan_stream(stream, tags):
    """Yield (tag, offset) for every literal match in a binary stream."""
    overlap = max(len(tag) for tag in tags) - 1
    previous = b""
    offset = 0
    while True:
        chunk = stream.read(CHUNK_SIZE)
        if not chunk:
            return
        data = previous + chunk
        base = offset - len(previous)
        for tag in tags:
            start = 0
            while True:
                found = data.find(tag, start)
                if found < 0:
                    break
                # Matches entirely in the preceding overlap were reported by
                # the prior chunk and must not be emitted again.
                if found + len(tag) > len(previous):
                    yield tag.decode("ascii"), base + found
                start = found + 1
        previous = data[-overlap:] if overlap else b""
        offset += len(chunk)


def scan_file(path, tags):
    try:
        with open(path, "rb") as source:
            prefix = source.read(4096)
            source.seek(0)
            kind = artifact_kind(prefix, path)
            for tag, offset in scan_stream(source, tags):
                yield path, kind, tag, offset
    except OSError as error:
        print(f"inventory_mma_tags: cannot read {path}: {error}", file=sys.stderr)


def scan_tar(path, tags):
    try:
        with tarfile.open(path, "r:*") as archive:
            for member in archive:
                if not member.isfile():
                    continue
                stream = archive.extractfile(member)
                if stream is None:
                    continue
                prefix = stream.read(4096)
                # Tar member streams cannot seek reliably.  Scan the prefix
                # plus the remaining content through a small adapter.
                contents = prefix + stream.read()
                kind = artifact_kind(prefix, member.name)
                for tag in tags:
                    start = 0
                    needle = tag
                    while True:
                        found = contents.find(needle, start)
                        if found < 0:
                            break
                        yield f"{path}!{member.name}", kind, tag.decode("ascii"), found
                        start = found + 1
    except (OSError, tarfile.TarError) as error:
        print(f"inventory_mma_tags: cannot inspect {path}: {error}", file=sys.stderr)


def scan_path(path, tags):
    if os.path.isdir(path):
        for base, directories, filenames in os.walk(path):
            directories.sort()
            for name in sorted(filenames):
                yield from scan_file(os.path.join(base, name), tags)
    elif tarfile.is_tarfile(path):
        yield from scan_tar(path, tags)
    else:
        yield from scan_file(path, tags)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tag", action="append", default=[],
                        help="ASCII tag to locate; repeatable (default: vdec_fb and vdec_es)")
    parser.add_argument("paths", nargs="+", help="file, directory, or tar archive")
    args = parser.parse_args()
    names = tuple(dict.fromkeys(args.tag or DEFAULT_TAGS))
    try:
        tags = tuple(name.encode("ascii") for name in names)
    except UnicodeEncodeError:
        parser.error("tags must be ASCII")
    if any(not tag for tag in tags):
        parser.error("tags must not be empty")

    print("path\tkind\ttag\toffset")
    records = 0
    for raw_path in args.paths:
        path = os.path.abspath(raw_path)
        if not os.path.exists(path):
            print(f"inventory_mma_tags: not found: {raw_path}", file=sys.stderr)
            return 2
        for record in scan_path(path, tags):
            print("\t".join(map(str, record)))
            records += 1
    print(f"# records={records}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())

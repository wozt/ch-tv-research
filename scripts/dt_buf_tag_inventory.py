#!/usr/bin/env python3
"""Inventory a read-only MStar Device Tree ``buf_tag`` directory offline.

The tool reads an extracted Device Tree snapshot; it never opens ``/sys`` or a
device node itself.  A buf_tag describes allocator policy/limits, not an
allocation, physical address, ownership lease, or CPU mapping.
"""

import argparse
import json
from pathlib import Path


def read_string(path):
    return path.read_bytes().rstrip(b"\0").decode("utf-8", "replace")


def read_integer(path):
    data = path.read_bytes()
    if not data or len(data) not in (1, 2, 4, 8):
        return None
    return int.from_bytes(data, "big")


def locate_buf_tag(root):
    root = Path(root)
    if root.name == "buf_tag":
        return root
    matches = list(root.glob("**/buf_tag"))
    if len(matches) != 1:
        raise ValueError("expected exactly one buf_tag directory below input")
    return matches[0]


def inventory(root):
    """Return sorted raw properties for every buf_tag child directory."""
    tags = locate_buf_tag(root)
    rows = []
    for node in sorted(path for path in tags.iterdir() if path.is_dir()):
        row = {"node": node.name}
        for key in ("name", "heaptype", "max_size", "miu", "normal_zone"):
            prop = node / key
            if not prop.is_file():
                continue
            row[key] = read_string(prop) if key == "name" else read_integer(prop)
        rows.append(row)
    return rows


def markdown(rows, root):
    lines = [f"# Device Tree buf_tag inventory: `{root}`", "",
             "Rows are allocator metadata only. They do not prove a live "
             "allocation, a physical address, ownership, or a CPU mapping.", "",
             "| Node | Name | Maximum size | MIU | Heap type | Normal zone |",
             "|---|---|---:|---:|---:|---:|"]
    for row in rows:
        maximum = row.get("max_size")
        lines.append("| `{}` | `{}` | {} | {} | {} | {} |".format(
            row["node"], row.get("name", ""),
            "—" if maximum is None else f"`0x{maximum:x}`",
            row.get("miu", "—"), row.get("heaptype", "—"),
            row.get("normal_zone", "—")))
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path,
                        help="extracted Device Tree root or its buf_tag directory")
    parser.add_argument("--format", choices=("json", "markdown"), default="json")
    args = parser.parse_args()
    rows = inventory(args.root)
    if args.format == "json":
        print(json.dumps({"root": str(args.root), "tags": rows}, indent=2,
                         sort_keys=True))
    else:
        print(markdown(rows, args.root), end="")


if __name__ == "__main__":
    main()

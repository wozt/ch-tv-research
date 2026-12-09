#!/usr/bin/env python3
"""Parse an MStar-style ``mmap.ini`` into a static reservation inventory.

This program only reads its input.  It deliberately keeps physical-address,
MIU, and CPU-mapping facts separate: an address in an MMAP configuration is a
boot-time reservation description, not a Linux virtual address or an
allocation handle.  The overlap report is consequently diagnostic only;
overlap does not imply that either region is free or incorrectly configured.
"""

import argparse
import json
import re
from pathlib import Path


FIELD_RE = re.compile(
    r"^\s*#define\s+([A-Za-z][A-Za-z0-9_]*)_"
    r"(LAYER|AVAILABLE|ADR|GAP_CHK|LEN|MEMORY_TYPE|CMA_HID)\s+(.+?)\s*$"
)
ALIGN_RE = re.compile(r"\bAlignment\s+(0x[0-9A-Fa-f]+|\d+)")
NUMBER_RE = re.compile(r"\b(0x[0-9A-Fa-f]+|\d+)\b")
MIU_RE = re.compile(r"\bMIU([012])\b")


def parse_int(text):
    """Return the first C-style integer in *text*, or ``None`` if symbolic."""
    match = NUMBER_RE.search(text)
    return int(match.group(1), 0) if match else None


def parse_mmap(text, source="<memory>"):
    """Return parsed MMAP reservations from one preprocessor-style file."""
    entries = {}
    for line_number, raw in enumerate(text.splitlines(), 1):
        code, _, comment = raw.partition("//")
        match = FIELD_RE.match(code)
        if not match:
            continue
        name, field, value = match.groups()
        entry = entries.setdefault(name, {"name": name, "source": source,
                                          "lines": {}})
        entry["lines"][field] = line_number
        if field == "MEMORY_TYPE":
            miu = MIU_RE.search(value)
            entry["miu"] = int(miu.group(1)) if miu else None
            entry["memory_type"] = value.strip()
            entry["cache_mode"] = next(
                (token for token in ("UNCACHE", "CACHE", "NONCACHE_BUFFERABLE")
                 if re.search(r"\b" + token + r"\b", value)), None)
            entry["cma_flag"] = bool(re.search(r"\bCMA\b", value))
        else:
            entry[field.lower()] = parse_int(value)
        if field == "ADR":
            alignment = ALIGN_RE.search(comment)
            entry["alignment"] = (int(alignment.group(1), 0)
                                  if alignment else None)

    result = []
    for entry in entries.values():
        # A usable reservation requires a concrete address and length.  Keep
        # zero length entries: consumers sometimes use them as optional IDs.
        if "adr" not in entry or "len" not in entry:
            continue
        if entry["adr"] is None or entry["len"] is None:
            continue
        entry["end"] = entry["adr"] + entry["len"]
        result.append(entry)
    return sorted(result, key=lambda item: (item.get("miu") is None,
                                             item.get("miu", -1), item["adr"],
                                             item["name"]))


def find_overlaps(entries):
    """Return non-empty interval intersections within the same known MIU."""
    overlaps = []
    for index, left in enumerate(entries):
        if left.get("miu") is None or left["len"] == 0:
            continue
        for right in entries[index + 1:]:
            if right.get("miu") != left["miu"] or right["len"] == 0:
                continue
            start = max(left["adr"], right["adr"])
            end = min(left["end"], right["end"])
            if start < end:
                overlaps.append({"miu": left["miu"], "start": start, "end": end,
                                 "left": left["name"], "right": right["name"]})
    return overlaps


def fmt(value):
    return "unknown" if value is None else f"0x{value:x}"


def markdown(entries, overlaps, source):
    lines = [f"# Static MMAP inventory: `{source}`", "",
             "This is a parsed configuration inventory. It is not proof of a "
             "Linux mapping, CMA allocation, ownership lease, or safe reuse.", "",
             "| Symbol | MIU | Physical start | Length | Alignment | Cache / CMA |",
             "|---|---:|---:|---:|---:|---|"]
    for item in entries:
        mode = item.get("cache_mode") or "unknown"
        if item.get("cma_flag"):
            mode += " / CMA flag"
        lines.append("| `{}` | {} | `{}` | `{}` | `{}` | {} |".format(
            item["name"], item.get("miu", "unknown"), fmt(item["adr"]),
            fmt(item["len"]), fmt(item.get("alignment")), mode))
    lines += ["", "## Numeric overlaps", "",
              "These overlaps may be intentional aliases or alternative layers; "
              "they do not authorize reuse.", ""]
    if not overlaps:
        lines.append("No non-empty same-MIU numeric overlap found.")
    else:
        lines += ["| MIU | Interval | Entries |", "|---:|---:|---|"]
        for item in overlaps:
            lines.append("| {} | `{}..{}` | `{}` / `{}` |".format(
                item["miu"], fmt(item["start"]), fmt(item["end"]),
                item["left"], item["right"]))
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mmap", type=Path, help="local mmap.ini-style input")
    parser.add_argument("--format", choices=("json", "markdown"), default="json")
    args = parser.parse_args()
    entries = parse_mmap(args.mmap.read_text(encoding="utf-8", errors="replace"),
                         str(args.mmap))
    overlaps = find_overlaps(entries)
    if args.format == "json":
        print(json.dumps({"source": str(args.mmap), "reservations": entries,
                          "overlaps": overlaps}, indent=2, sort_keys=True))
    else:
        print(markdown(entries, overlaps, str(args.mmap)), end="")


if __name__ == "__main__":
    main()

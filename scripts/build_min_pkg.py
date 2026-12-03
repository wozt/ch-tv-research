#!/usr/bin/env python3
"""Build a minimal MStar ChiefUpgrade package containing ONLY one partition.

Unlike repack_mstar.py (which keeps every partition and swaps one image),
this drops every filepartload block that does not target the chosen
partition, along with its mmc write/store_secure_info terminator.
Result: a small official-flow package that only rewrites e.g. cusdata.

Usage: build_min_pkg.py <orig.bin> <new.bin> <partition> [new_partition.img]

If new_partition.img is omitted, the partition's chunks are kept verbatim
(stock content) — useful to strip a package down without modifying it.
Chunk CRC32 (mw lines) is recomputed when an image is replaced, same as
repack_mstar.py. store_secure_info lines inside dropped blocks disappear
with them; the target partition must be unsigned (cusdata, customer,
APPCACHE, oad, ...).
"""
import lzma, struct, sys, zlib
from pathlib import Path

SECTOR = 512
LZMA_PROP = 0x5D
LZMA_DICT = 0x4000000


def compress(raw: bytes) -> bytes:
    filters = [{"id": lzma.FILTER_LZMA1, "lc": 3, "lp": 0, "pb": 2,
                "dict_size": LZMA_DICT}]
    c = lzma.LZMACompressor(format=lzma.FORMAT_RAW, filters=filters)
    body = c.compress(raw) + c.flush()
    return (bytes([LZMA_PROP]) + struct.pack("<I", LZMA_DICT)
            + struct.pack("<Q", len(raw)) + body)


def main():
    orig_path, new_path, target_part = sys.argv[1:4]
    img_path = sys.argv[4] if len(sys.argv) > 4 else None
    orig = Path(orig_path).read_bytes()
    new_img = Path(img_path).read_bytes() if img_path else None

    header = orig[:0x10000]
    end = header.find(b"\0")
    lines = header[:end].decode("ascii").splitlines()

    # Pass 1: index filepartload blocks -> (start, end_incl, part, out_size, woff)
    blocks = []
    i = 0
    while i < len(lines):
        if not lines[i].startswith("filepartload "):
            i += 1
            continue
        j = i + 1
        out_size = part = None
        woff = 0
        while j < len(lines):
            b = lines[j]
            if b.startswith("crc32 "):
                out_size = int(b.split()[2], 16)
            if b.startswith("mmc write") or b.startswith("store_secure_info"):
                f = b.split()
                if f[1] in ("write.p", "write.p.continue", "write.p.cont"):
                    part = f[3]
                    if "continue" in f[1] or "cont" in f[1]:
                        woff = int(f[4], 16) * SECTOR
                break
            j += 1
        blocks.append({"start": i, "end": j, "part": part,
                       "out_size": out_size, "woff": woff})
        i = j + 1

    # Decide: keep only blocks whose mmc target == target_part
    kept = {}
    for idx, b in enumerate(blocks):
        if b["part"] and b["part"].lower() == target_part.lower():
            kept[idx] = b
    if not kept:
        raise SystemExit("no chunks matched partition " + target_part)

    # Pass 2: emit script minus everything belonging to other partitions.
    # Danger: the stock script contains orphan `mw`+`mmc write*` zero-fill
    # pairs outside filepartload blocks — they must be dropped too, else a
    # "minimal" package would zero out APP/APPCACHE/MSLIB.
    out = bytearray()
    pos = 0x10000
    emitted = []
    bi = 0
    i = 0
    nrep = ndrop = 0
    pending_mw = []          # consecutive standalone `mw` lines awaiting their write

    def flush_mw(keepit):
        nonlocal pending_mw
        if keepit:
            emitted.extend(pending_mw)
        pending_mw = []

    while i < len(lines):
        ln = lines[i]
        if not ln.startswith("filepartload "):
            f = ln.split()
            if ln.startswith("mw "):
                pending_mw.append(ln)
                i += 1
                continue
            if ln.startswith("mmc write") or ln.startswith("store_secure_info"):
                # standalone write / secure-info: partition = arg after addr
                part = f[3] if len(f) > 3 else ""
                keepit = (part.lower() == target_part.lower()
                        and not ln.startswith("store_secure_info"))
                flush_mw(keepit)
                if keepit:
                    emitted.append(ln)
                else:
                    ndrop += 1
                i += 1
                continue
            # any other line ends a pending mw run -> keep mw's (harmless DRAM writes)
            flush_mw(True)
            emitted.append(ln)
            i += 1
            continue
        b = blocks[bi]
        assert b["start"] == i
        j = b["end"]
        block = lines[i:j + 1]
        f = ln.split()
        src_off, src_size = int(f[3], 16), int(f[4], 16)
        if b["part"] and b["part"].lower() == target_part.lower():
            flush_mw(True)
            if new_img is not None:
                data = new_img[b["woff"]:b["woff"] + b["out_size"]]
                if len(data) != b["out_size"]:
                    raise SystemExit(f"chunk {bi}: slice {len(data):#x} != "
                                     f"{b['out_size']:#x}")
                comp = compress(data)
                mw_new = zlib.crc32(data) & 0xFFFFFFFF
                nrep += 1
            else:
                comp = orig[src_off:src_off + src_size]
                mw_new = None
                for bl in block:
                    if bl.startswith("mw "):
                        ff = bl.split()
                        if len(ff) > 3 and ff[2] != "0":
                            mw_new = int(ff[2], 16)
                if mw_new is None:
                    raise SystemExit(f"chunk {bi}: no mw crc found")
            nf = f[:]
            nf[3] = hex(pos)
            nf[4] = hex(len(comp))
            emitted.append(" ".join(nf))
            for bl in block[1:-1]:
                if bl.startswith("mw "):
                    ff = bl.split()
                    if len(ff) > 3 and ff[2] != "0":
                        ff[2] = hex(mw_new)
                        bl = " ".join(ff)
                emitted.append(bl)
            emitted.append(block[-1])
            out += comp
            pos += len(comp)
        else:
            flush_mw(False)
            ndrop += 1
            # drop whole block (filepartload..mmc write/store_secure_info)
        bi += 1
        i = j + 1
    flush_mw(True)

    script_bytes = ("\n".join(emitted) + "\n").encode("ascii")
    if len(script_bytes) > 0x10000:
        raise SystemExit(f"script too big: {len(script_bytes)}")
    final = script_bytes.ljust(0x10000, b"\0") + bytes(out)
    Path(new_path).write_bytes(final)
    print(f"wrote {new_path}: {len(final)} bytes "
          f"({len(kept)} {target_part} chunks kept, {nrep} replaced, {ndrop} dropped)")


if __name__ == "__main__":
    main()

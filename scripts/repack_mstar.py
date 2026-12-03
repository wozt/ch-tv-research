#!/usr/bin/env python3
"""Repack a MStar ChiefUpgrade package with modified partition chunks.

Usage: repack_mstar.py <orig.bin> <new.bin> <partition> <new_partition.img>

Chunk integrity is plain CRC32 (zlib) embedded in the header script, so chunks
can be replaced freely. store_secure_info lines are preserved verbatim.
"""
import lzma, struct, sys, zlib
from pathlib import Path

SECTOR = 512
LZMA_PROP = 0x5D          # lc=3 lp=0 pb=2 (observed in stock chunks)
LZMA_DICT = 0x4000000     # 64 MiB


def compress(raw: bytes) -> bytes:
    filters = [{"id": lzma.FILTER_LZMA1, "lc": 3, "lp": 0, "pb": 2,
                "dict_size": LZMA_DICT}]
    c = lzma.LZMACompressor(format=lzma.FORMAT_RAW, filters=filters)
    body = c.compress(raw) + c.flush()
    hdr = bytes([LZMA_PROP]) + struct.pack("<I", LZMA_DICT) + struct.pack("<Q", len(raw))
    return hdr + body


def main():
    orig_path, new_path, target_part, img_path = sys.argv[1:5]
    orig = Path(orig_path).read_bytes()
    new_img = Path(img_path).read_bytes()
    header = orig[:0x10000]
    end = header.find(b"\0")
    lines = header[:end].decode("ascii").splitlines()

    # Pass 1: index every filepartload block -> (start_line, end_line, part, out_size, write_offset_bytes)
    blocks = []
    i = 0
    while i < len(lines):
        ln = lines[i]
        if not ln.startswith("filepartload "):
            i += 1
            continue
        j = i + 1
        out_size = None
        part = None
        woff = 0
        while j < len(lines):
            b = lines[j]
            if b.startswith("crc32 "):
                out_size = int(b.split()[2], 16)
            if b.startswith("mmc write") or b.startswith("store_secure_info"):
                f = b.split()
                # mmc write[.p|.continue|.boot] <addr> <part> [off] [size] [flag]
                if f[1] in ("write.p", "write.p.continue", "write.p.cont"):
                    part = f[3]
                    if "continue" in f[1] or "cont" in f[1]:
                        woff = int(f[4], 16) * SECTOR
                break
            j += 1
        blocks.append({"start": i, "end": j, "part": part,
                       "out_size": out_size, "woff": woff})
        i = j + 1

    # Decide replacements: chunks whose mmc target == target_part
    repl = {}
    for idx, b in enumerate(blocks):
        if b["part"] and b["part"].lower() == target_part.lower():
            if b["out_size"] is None:
                raise SystemExit(f"chunk {idx}: no crc32 size")
            data = new_img[b["woff"]:b["woff"] + b["out_size"]]
            if len(data) != b["out_size"]:
                raise SystemExit(f"chunk {idx}: slice {len(data):#x} != {b['out_size']:#x} "
                                 f"(woff={b['woff']:#x})")
            repl[idx] = data

    if not repl:
        raise SystemExit("no chunks matched partition " + target_part)

    # Pass 2: re-emit script + file
    out = bytearray(b"\0" * 0x10000)
    pos = 0x10000
    emitted = []
    bi = 0
    i = 0
    nrep = 0
    while i < len(lines):
        ln = lines[i]
        if not ln.startswith("filepartload "):
            emitted.append(ln)
            i += 1
            continue
        b = blocks[bi]
        assert b["start"] == i
        j = b["end"]
        block = lines[i:j + 1]
        f = ln.split()
        src_off, src_size = int(f[3], 16), int(f[4], 16)
        if bi in repl:
            comp = compress(repl[bi])
            mw_new = zlib.crc32(repl[bi]) & 0xFFFFFFFF
            nrep += 1
        else:
            comp = orig[src_off:src_off + src_size]
            # recover original mw value from block
            mw_new = None
            for bl in block:
                if bl.startswith("mw "):
                    ff = bl.split()
                    if len(ff) > 3 and ff[2] != "0":
                        mw_new = int(ff[2], 16)
            if mw_new is None:
                raise SystemExit(f"chunk {bi}: no mw crc found")
        # emit transformed block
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
        bi += 1
        i = j + 1

    script_bytes = ("\n".join(emitted) + "\n").encode("ascii")
    if len(script_bytes) > 0x10000:
        raise SystemExit(f"script too big: {len(script_bytes)}")
    out[0x10000 - len(script_bytes):0x10000] = script_bytes  # keep header at offset 0!
    # Actually script must start at offset 0 of file, chunks after 0x10000.
    # Rebuild properly:
    final = bytearray()
    final += script_bytes.ljust(0x10000, b"\0")
    final += bytes(out[0x10000:])
    Path(new_path).write_bytes(bytes(final))
    print(f"wrote {new_path}: {len(final)} bytes, {len(blocks)} chunks, {nrep} replaced")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Statically recover a 32-bit ARM MMSDK porting-ID dispatch table.

The input is an offline ELF and an explicitly supplied ARM branch table.  A
case reports both the string passed to the MMAP resolver and the destination
0x38-byte BSS record when those values are visible in the selected basic
block.  ``default_name`` means that the case did not replace the function's
initial string; it is not a claim that the corresponding MMAP reservation
exists or can be used.
"""

import argparse
import json
import struct
from pathlib import Path

try:
    from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM
    from capstone.arm import ARM_OP_MEM, ARM_OP_REG, ARM_REG_PC
except ImportError as exc:
    raise SystemExit("Capstone for Python is required (for example: python3-capstone)") from exc


PT_LOAD = 1


def load_elf32(path):
    data = path.read_bytes()
    if data[:6] != b"\x7fELF\x01\x01":
        raise ValueError("expected a little-endian ELF32 file")
    phoff, = struct.unpack_from("<I", data, 28)
    phentsize, phnum = struct.unpack_from("<HH", data, 42)
    segments = []
    for index in range(phnum):
        offset = phoff + index * phentsize
        p_type, p_offset, p_vaddr, _, p_filesz, _, _, _ = struct.unpack_from(
            "<IIIIIIII", data, offset
        )
        if p_type == PT_LOAD:
            segments.append((p_vaddr, data[p_offset:p_offset + p_filesz]))
    return segments


def read_at(segments, address, size):
    for vaddr, data in segments:
        offset = address - vaddr
        if 0 <= offset and offset + size <= len(data):
            return data[offset:offset + size]
    raise ValueError(f"address 0x{address:08x} is outside file-backed PT_LOAD data")


def u32_at(segments, address):
    return struct.unpack("<I", read_at(segments, address, 4))[0]


def c_string(segments, address):
    result = bytearray()
    for offset in range(256):
        byte = read_at(segments, address + offset, 1)
        if byte == b"\0":
            return result.decode("ascii", "replace")
        result += byte
    return result.decode("ascii", "replace") + "…"


def arm_branch_target(address, word):
    """Return the target of an unconditional ARM ``b`` instruction word."""
    if word >> 28 != 0xE or (word >> 25) & 0x7 != 0x5:
        raise ValueError(f"0x{address:08x} is not an unconditional ARM B")
    offset = word & 0x00FFFFFF
    if offset & 0x00800000:
        offset -= 0x01000000
    return (address + 8 + (offset << 2)) & 0xFFFFFFFF


def immediate_pc_value(segments, instructions, start, register):
    """Resolve ``ldr register,[pc,#x]`` then ``add register,pc,register``."""
    for index, insn in enumerate(instructions):
        if (insn.mnemonic != "ldr" or len(insn.operands) != 2
                or insn.operands[0].type != ARM_OP_REG
                or insn.reg_name(insn.operands[0].reg) != register
                or insn.operands[1].type != ARM_OP_MEM
                or insn.operands[1].mem.base != ARM_REG_PC):
            continue
        literal = u32_at(segments, insn.address + 8 + insn.operands[1].mem.disp)
        for candidate in instructions[index + 1:]:
            if (candidate.mnemonic == "add" and len(candidate.operands) == 3
                    and candidate.operands[0].type == ARM_OP_REG
                    and candidate.operands[1].type == ARM_OP_REG
                    and candidate.operands[2].type == ARM_OP_REG
                    and candidate.reg_name(candidate.operands[0].reg) == register
                    and candidate.operands[1].reg == ARM_REG_PC
                    and candidate.reg_name(candidate.operands[2].reg) == register):
                return (candidate.address + 8 + literal) & 0xFFFFFFFF
    return None


def basic_block(segments, address):
    """Disassemble until the case's unconditional tail branch, without CFG guesses."""
    disassembler = Cs(CS_ARCH_ARM, CS_MODE_ARM)
    disassembler.detail = True
    result = []
    for insn in disassembler.disasm(read_at(segments, address, 64), address):
        result.append(insn)
        if insn.mnemonic == "b":
            break
    return result


def extract(segments, table, count, default_name):
    rows = []
    for porting_id in range(count):
        entry = table + 4 * porting_id
        target = arm_branch_target(entry, u32_at(segments, entry))
        block = basic_block(segments, target)
        name_address = immediate_pc_value(segments, block, target, "r1")
        record_address = immediate_pc_value(segments, block, target, "r8")
        rows.append({
            "porting_id": porting_id,
            "table_entry": entry,
            "case_address": target,
            "mmap_name": c_string(segments, name_address) if name_address else default_name,
            "name_source": "case" if name_address else "default_name",
            "record_address": record_address,
        })
    return rows


def markdown(rows, elf, table):
    lines = [f"# MMSDK porting MMAP dispatch: `{elf}`", "",
             f"ARM branch table: `0x{table:08x}`. Values are static ELF virtual "
             "addresses, not runtime physical addresses.", "",
             "| Porting ID | MMAP name passed to resolver | Name source | BSS record | Case |",
             "|---:|---|---|---:|---:|"]
    for row in rows:
        record = "—" if row["record_address"] is None else f"`0x{row['record_address']:08x}`"
        lines.append("| {} | `{}` | {} | {} | `0x{:08x}` |".format(
            row["porting_id"], row["mmap_name"], row["name_source"], record,
            row["case_address"]))
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path, help="local ARM ELF to analyse")
    parser.add_argument("--table", required=True, type=lambda value: int(value, 0),
                        help="virtual address of the ARM branch table")
    parser.add_argument("--count", required=True, type=int, help="number of table entries")
    parser.add_argument("--default-name", default="E_MMAP_ID_INVALID",
                        help="name retained by cases without a local assignment")
    parser.add_argument("--format", choices=("json", "markdown"), default="markdown")
    args = parser.parse_args()
    if args.count < 1:
        raise SystemExit("--count must be positive")
    segments = load_elf32(args.elf)
    rows = extract(segments, args.table, args.count, args.default_name)
    if args.format == "json":
        print(json.dumps({"elf": str(args.elf), "table": args.table,
                          "entries": rows}, indent=2, sort_keys=True))
    else:
        print(markdown(rows, args.elf, args.table), end="")


if __name__ == "__main__":
    main()

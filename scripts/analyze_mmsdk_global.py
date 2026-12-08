#!/usr/bin/env python3
"""Trace direct ARM accesses to an MMSDK global object without executing it.

The target library is supplied explicitly and is never modified.  The script
uses the ELF load map plus Capstone disassembly to recognise the usual ARM PIC
sequence that obtains a global-pointer slot, then reports direct loads and
stores made through that object.  It intentionally does not infer a runtime
physical address, allocation ownership, or VPU compatibility.
"""

import argparse
import struct
import sys
from collections import Counter
from pathlib import Path

try:
    from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM
    from capstone.arm import ARM_OP_IMM, ARM_OP_MEM, ARM_OP_REG, ARM_REG_PC
except ImportError as exc:
    raise SystemExit("Capstone for Python is required (for example: python3-capstone)") from exc


PT_LOAD = 1
PF_X = 1


def load_elf32(path):
    """Return executable PT_LOAD segments as (vaddr, bytes)."""
    data = path.read_bytes()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise ValueError("expected a little-endian ELF32 file")
    e_phoff, = struct.unpack_from("<I", data, 28)
    e_phentsize, e_phnum = struct.unpack_from("<HH", data, 42)
    segments = []
    for index in range(e_phnum):
        off = e_phoff + index * e_phentsize
        p_type, p_offset, p_vaddr, _, p_filesz, _, p_flags, _ = struct.unpack_from(
            "<IIIIIIII", data, off
        )
        if p_type == PT_LOAD:
            segments.append((p_vaddr, data[p_offset:p_offset + p_filesz], p_flags))
    return segments


def u32_at(segments, address):
    for vaddr, data, _ in segments:
        offset = address - vaddr
        if 0 <= offset <= len(data) - 4:
            return struct.unpack_from("<I", data, offset)[0]
    return None


def reg_name(insn, reg):
    return insn.reg_name(reg)


def clear_written(insn, values, keep=()):
    _, written = insn.regs_access()
    for reg in written:
        if reg not in keep:
            values.pop(reg, None)


def trace(segments, slot, requested_field):
    md = Cs(CS_ARCH_ARM, CS_MODE_ARM)
    md.detail = True
    md.skipdata = True
    records = []
    calls = []
    fields = Counter()

    for vaddr, data, flags in segments:
        if not flags & PF_X:
            continue
        values = {}
        previous = None
        for insn in md.disasm(data, vaddr):
            if previous is None or insn.address != previous + 4:
                values.clear()
            previous = insn.address
            if insn.id == 0:  # Capstone SKIPDATA pseudo-instruction.
                values.clear()
                continue
            mnemonic = insn.mnemonic
            ops = insn.operands

            # ldr Rx, [pc, #imm] reads a PIC literal.  Store the literal value
            # rather than treating it as an address until an ADD confirms it.
            if (mnemonic == "ldr" and len(ops) == 2 and ops[0].type == ARM_OP_REG
                    and ops[1].type == ARM_OP_MEM and ops[1].mem.base == ARM_REG_PC):
                literal = u32_at(segments, insn.address + 8 + ops[1].mem.disp)
                clear_written(insn, values, keep=(ops[0].reg,))
                if literal is not None:
                    values[ops[0].reg] = ("literal", literal)
                continue

            # add Rd, pc, Rx is the ARM PIC sequence used to form the slot.
            if (mnemonic == "add" and len(ops) == 3 and ops[0].type == ARM_OP_REG
                    and ops[1].type == ARM_OP_REG and ops[1].reg == ARM_REG_PC
                    and ops[2].type == ARM_OP_REG):
                source = values.get(ops[2].reg)
                clear_written(insn, values, keep=(ops[0].reg,))
                if source and source[0] == "literal":
                    address = (insn.address + 8 + source[1]) & 0xFFFFFFFF
                    if address == slot:
                        values[ops[0].reg] = ("slot", 0)
                continue

            # Copy aliases conservatively.
            if (mnemonic == "mov" and len(ops) == 2 and ops[0].type == ARM_OP_REG
                    and ops[1].type == ARM_OP_REG):
                source = values.get(ops[1].reg)
                clear_written(insn, values, keep=(ops[0].reg,))
                if source:
                    values[ops[0].reg] = source
                continue

            # Pointer arithmetic keeps an object-relative provenance.
            if (mnemonic in ("add", "sub") and len(ops) == 3
                    and ops[0].type == ARM_OP_REG and ops[1].type == ARM_OP_REG
                    and ops[2].type == ARM_OP_IMM):
                source = values.get(ops[1].reg)
                clear_written(insn, values, keep=(ops[0].reg,))
                if source and source[0] == "object":
                    delta = ops[2].imm if mnemonic == "add" else -ops[2].imm
                    values[ops[0].reg] = ("object", source[1] + delta)
                continue

            # ldr through the global pointer slot yields the global object.
            if (mnemonic == "ldr" and len(ops) == 2 and ops[0].type == ARM_OP_REG
                    and ops[1].type == ARM_OP_MEM):
                base = values.get(ops[1].mem.base)
                clear_written(insn, values)
                if base == ("slot", 0) and ops[1].mem.disp == 0:
                    values[ops[0].reg] = ("object", 0)
                    continue
                if base and base[0] == "object":
                    offset = base[1] + ops[1].mem.disp
                    fields[("read", offset)] += 1
                    if requested_field is None or offset == requested_field:
                        records.append((insn.address, "read", offset, insn.mnemonic, insn.op_str))
                    # The dereferenced field may be a pointer, but it is not
                    # another alias of the global object.  Keep it distinct so
                    # writes to a pointed-to configuration cannot be reported
                    # as writes to the global object itself.
                    values[ops[0].reg] = ("pointee", offset)
                continue

            # str through a direct object alias is an observed write.  Indexed
            # addressing is deliberately excluded: it needs separate proof.
            if (mnemonic.startswith("str") and len(ops) == 2
                    and ops[1].type == ARM_OP_MEM and ops[1].mem.index == 0):
                base = values.get(ops[1].mem.base)
                if base and base[0] == "object":
                    offset = base[1] + ops[1].mem.disp
                    fields[("write", offset)] += 1
                    if requested_field is None or offset == requested_field:
                        records.append((insn.address, "write", offset, insn.mnemonic, insn.op_str))

            # Calls clobber the AAPCS caller-saved registers; preserving the
            # callee-saved registers prevents stale aliases without losing
            # normal r4-r11 object bases.
            if mnemonic in ("bl", "blx"):
                for reg in list(values):
                    provenance = values[reg]
                    if (insn.reg_name(reg) in {"r0", "r1", "r2", "r3"}
                            and provenance[0] == "object"
                            and (requested_field is None or provenance[1] == requested_field)):
                        calls.append((insn.address, insn.reg_name(reg), provenance[1],
                                      insn.mnemonic, insn.op_str))
                for key in list(values):
                    if insn.reg_name(key) in {"r0", "r1", "r2", "r3", "r12"}:
                        values.pop(key, None)
            else:
                clear_written(insn, values)
            if mnemonic == "bx" or mnemonic == "pop" or mnemonic == "b":
                values.clear()
    return records, fields, calls


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path, help="local ARM ELF to analyse")
    parser.add_argument("--slot", required=True, type=lambda s: int(s, 0),
                        help="virtual address of the pointer slot")
    parser.add_argument("--field", type=lambda s: int(s, 0),
                        help="only report this object offset")
    args = parser.parse_args()
    segments = load_elf32(args.elf)
    records, fields, calls = trace(segments, args.slot, args.field)
    print(f"ELF: {args.elf}")
    print(f"global pointer slot: 0x{args.slot:08x}")
    if args.field is not None:
        print(f"requested field: +0x{args.field:x}")
    print("direct accesses:")
    for address, kind, offset, mnemonic, operands in records:
        print(f"  0x{address:08x} {kind:5s} +0x{offset:x}: {mnemonic} {operands}")
    print("calls receiving a direct global-object pointer:")
    for address, register, offset, mnemonic, operands in calls:
        print(f"  0x{address:08x} {register}=object+0x{offset:x}: {mnemonic} {operands}")
    print("field summary:")
    for (kind, offset), count in sorted(fields.items(), key=lambda item: (item[0][1], item[0][0])):
        if args.field is None or offset == args.field:
            print(f"  {kind:5s} +0x{offset:x}: {count}")


if __name__ == "__main__":
    main()

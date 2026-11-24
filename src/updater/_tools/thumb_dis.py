#!/usr/bin/env python3
"""Thumb disassembler with literal-pool resolution for program.bin (VA base 0x06280000)."""
import sys
import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

BASE = 0x06280000
BIN = "/work/output/decrypted/program.bin"

with open(BIN, "rb") as f:
    DATA = f.read()

md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
md.detail = False


def rd(va, n):
    off = va - BASE
    return DATA[off:off + n]


def u32(va):
    return struct.unpack_from("<I", DATA, va - BASE)[0]


def cstr(va, maxlen=40):
    off = va - BASE
    if not (0 <= off < len(DATA)):
        return None
    end = DATA.find(b"\x00", off, off + maxlen)
    if end < 0:
        return None
    try:
        s = DATA[off:end].decode("ascii")
        if all(0x20 <= ord(c) < 0x7f for c in s) and len(s) >= 2:
            return s
    except UnicodeDecodeError:
        pass
    return None


def disas(start, count=None, end=None, stop_at_pop=True):
    """Disassemble `count` instructions (or up to `end`) from Thumb VA `start`."""
    off = start - BASE
    code = DATA[off: off + (end - start if end else count * 4 + 16)]
    n = 0
    prev_push_pop = False
    for insn in md.disasm(code, start):
        line = "0x%08x  %-8s %s" % (insn.address, insn.mnemonic, insn.op_str)
        # literal pool hints
        if insn.mnemonic == "ldr" and "[pc" in insn.op_str:
            try:
                imm = int(insn.op_str.split("#")[1].rstrip("]"), 0)
            except Exception:
                imm = None
            if imm is not None:
                poolva = (insn.address + 4) & ~3
                poolva += imm
                try:
                    v = u32(poolva)
                except Exception:
                    v = None
                if v is not None:
                    note = "  ; [pool@0x%08x] = 0x%08x" % (poolva, v)
                    if v >= BASE and v - BASE < len(DATA):
                        s = cstr(v)
                        if s:
                            note += ' -> "%s"' % s
                        else:
                            note += " (VA)"
                    line += note
        print(line)
        n += 1
        # heuristic end: pop {...,pc} then a non-code boundary
        if insn.mnemonic == "pop" and "pc" in insn.op_str:
            prev_push_pop = True
            if stop_at_pop:
                break
        if count and n >= count:
            break
        if end and insn.address + insn.size >= end:
            break
        if insn.mnemonic in ("bx", "blx") and insn.op_str in ("lr",):
            pass


if __name__ == "__main__":
    start = int(sys.argv[1], 16)
    if len(sys.argv) > 2 and sys.argv[2] != "-":
        end = int(sys.argv[2], 16)
        disas(start, end=end)
    else:
        disas(start, count=200)

#!/usr/bin/env python
# -*- coding: utf-8 -*-
# 临时脚本：dump sys_call_table 前若干项 + 核对关键符号地址（用后即删）
import sys
from elftools.elf.elffile import ELFFile

ELF = "/work/output/rea/vmlinux_with_symbols.elf"

def read_va(elf, va, size):
    for seg in elf.iter_segments():
        if seg["p_type"] != "PT_LOAD":
            continue
        vaddr = seg["p_vaddr"]; memsz = seg["p_memsz"]; filesz = seg["p_filesz"]
        if vaddr <= va < vaddr + filesz:
            off = va - vaddr
            data = seg.data()
            return data[off:off+size]
    return None

with open(ELF, "rb") as f:
    elf = ELFFile(f)
    symtab = elf.get_section_by_name(".symtab")
    # 1) 核对符号
    for want in ("call_usermodehelper", "request_firmware_direct",
                 "request_firmware_work_func", "vector_swi", "commit_creds",
                 "prepare_kernel_cred", "__usermodehelper_set_disable_depth"):
        for s in symtab.iter_symbols():
            if s.name == want:
                print("SYM %-36s 0x%08x size=%d" % (want, s["st_value"], s["st_size"]))
                break
    # 2) 找 0xc0029468 / 0xc01af630 附近符号
    print()
    for probe in (0xc0029468, 0xc01af630, 0xc000daa0):
        best = None
        for s in symtab.iter_symbols():
            v = s["st_value"]
            if v and v <= probe and s["st_info"]["type"] == "STT_FUNC":
                if best is None or v > best[1]:
                    best = (s.name, v)
        print("AT 0x%08x -> %s @0x%08x" % (probe, best[0], best[1]))
    # 3) dump sys_call_table
    print()
    tbl_va = 0xc000db64
    raw = read_va(elf, tbl_va, 4 * 96)
    import struct
    vals = struct.unpack("<96I", raw)
    # 建立地址->名字索引
    byaddr = {}
    for s in symtab.iter_symbols():
        v = s["st_value"]
        if v and s["st_info"]["type"] in ("STT_FUNC",):
            byaddr.setdefault(v, s.name)
    for i, v in enumerate(vals):
        nm = byaddr.get(v, "?")
        print("sys_call_table[%2d] = 0x%08x  %s" % (i, v, nm))

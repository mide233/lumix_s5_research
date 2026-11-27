#!/usr/bin/env python3
"""Luminol (LMNL) SD binary container packer and inspector for LUMIX DC-S5.

Wraps a raw ARM Thumb module binary into a 64-byte LMNL header + payload
suitable for loading by the resident Luminol green-zone stub from
a:\\LUMINOL.BIN (or b:\\LUMINOL.BIN).

Examples:
    python3 tools/mk_luminol.py --input output/luminol/mod_hello.bin \
        --elf output/luminol/mod_hello.elf --name luminol_hello \
        --min-ver 0x0270 --max-ver 0x0290 -o output/luminol/LUMINOL.BIN

    python3 tools/mk_luminol.py --inspect output/luminol/LUMINOL.BIN
"""
from __future__ import annotations

import argparse
import os
import re
import struct
import subprocess
import sys
import zlib

LUMINOL_MAGIC = 0x4C4E4D4C  # "LMNL"
LUMINOL_HDR_VER = 1
HDR_FMT = "<IHHHHIIIII32s"
HDR_SIZE = struct.calcsize(HDR_FMT)
assert HDR_SIZE == 64

WIN0 = (0x06371000, 0x063B0000)
WIN1 = (0x0F000000, 0x0F1F0000)


def addr_allowed(addr: int, total_size: int) -> bool:
    if (addr & 3) != 0 or total_size <= 0:
        return False
    end = addr + total_size
    return (WIN0[0] <= addr and end <= WIN0[1]) or (WIN1[0] <= addr and end <= WIN1[1])


def query_elf_info(elf_path: str) -> tuple[int, int, int]:
    """Return (load_addr, entry_offset, bss_size) from an ARM ELF."""
    out = subprocess.check_output(["arm-none-eabi-readelf", "-h", "-S", elf_path], text=True)
    m_entry = re.search(r"Entry point address:\s+(0x[0-9a-fA-F]+)", out)
    if not m_entry:
        raise RuntimeError(f"cannot find entry point in {elf_path}")
    entry_va = int(m_entry.group(1), 16)

    load_addr = None
    bss_size = 0
    for line in out.splitlines():
        m = re.match(
            r"\s*\[\s*\d+\]\s+(\S+)\s+\S+\s+([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+([0-9a-fA-F]+)",
            line,
        )
        if not m:
            continue
        sec, addr_s, size_s = m.group(1), m.group(2), m.group(3)
        addr = int(addr_s, 16)
        size = int(size_s, 16)
        if sec == ".text":
            load_addr = addr
        elif sec == ".bss":
            bss_size = size
    if load_addr is None:
        raise RuntimeError(f"cannot find .text address in {elf_path}")
    entry_off = entry_va - load_addr
    return load_addr, entry_off, bss_size


def pack_luminol(
    payload: bytes,
    load_addr: int,
    entry_offset: int,
    bss_size: int,
    min_ver: int,
    max_ver: int,
    name: str,
    flags: int = 0,
) -> bytes:
    if not addr_allowed(load_addr, len(payload) + bss_size):
        raise ValueError(
            f"load_addr=0x{load_addr:08x} + size=0x{len(payload)+bss_size:x} "
            f"outside allowed windows {hex(WIN0[0])}..{hex(WIN0[1])} / {hex(WIN1[0])}..{hex(WIN1[1])}"
        )
    if (entry_offset & ~1) >= len(payload):
        raise ValueError(f"entry_offset=0x{entry_offset:x} outside payload_size=0x{len(payload):x}")
    name_b = name.encode("ascii")[:31]
    name_b = name_b + b"\x00" * (32 - len(name_b))
    crc = zlib.crc32(payload) & 0xFFFFFFFF
    hdr = struct.pack(
        HDR_FMT,
        LUMINOL_MAGIC,
        LUMINOL_HDR_VER,
        flags & 0xFFFF,
        min_ver & 0xFFFF,
        max_ver & 0xFFFF,
        load_addr,
        entry_offset | 1,
        len(payload),
        bss_size,
        crc,
        name_b,
    )
    return hdr + payload


def inspect_luminol(path: str) -> int:
    data = open(path, "rb").read()
    if len(data) < HDR_SIZE:
        print(f"ERROR: file too short ({len(data)} < {HDR_SIZE})")
        return 1
    (
        magic,
        hdr_ver,
        flags,
        min_ver,
        max_ver,
        load_addr,
        entry_off,
        payload_sz,
        bss_sz,
        crc,
        name_b,
    ) = struct.unpack_from(HDR_FMT, data, 0)
    payload = data[HDR_SIZE : HDR_SIZE + payload_sz]
    calc_crc = zlib.crc32(payload) & 0xFFFFFFFF
    name = name_b.split(b"\x00", 1)[0].decode("ascii", "replace")
    ok_magic = magic == LUMINOL_MAGIC and hdr_ver == LUMINOL_HDR_VER
    ok_len = len(payload) == payload_sz
    ok_crc = calc_crc == crc
    ok_addr = addr_allowed(load_addr, payload_sz + bss_sz)
    print(f"File         : {path} ({len(data)} bytes)")
    print(f"Magic/Ver    : 0x{magic:08x} (v{hdr_ver}) {'OK' if ok_magic else 'BAD'}")
    print(f"Name         : {name!r}")
    print(f"Body Ver     : 0x{min_ver:04x} .. 0x{max_ver:04x}")
    print(f"Load Addr    : 0x{load_addr:08x}  Entry=+0x{entry_off:x} (VA 0x{load_addr+entry_off:08x}) {'OK' if ok_addr else 'BAD'}")
    print(f"Payload/BSS  : {payload_sz} B + {bss_sz} B BSS {'OK' if ok_len else 'TRUNCATED'}")
    print(f"CRC32        : 0x{crc:08x} (calc 0x{calc_crc:08x}) {'OK' if ok_crc else 'MISMATCH'}")
    return 0 if (ok_magic and ok_len and ok_crc and ok_addr) else 1


def main() -> int:
    ap = argparse.ArgumentParser(description="Luminol LMNL container packer & inspector")
    ap.add_argument("--inspect", metavar="FILE", help="inspect and verify an existing LUMINOL.BIN")
    ap.add_argument("--input", "-i", help="raw Thumb payload binary (.bin)")
    ap.add_argument("--elf", help="optional ELF to auto-extract load_addr, entry_offset, bss_size")
    ap.add_argument("--output", "-o", help="output LUMINOL.BIN path")
    ap.add_argument("--load-addr", type=lambda x: int(x, 0), default=None)
    ap.add_argument("--entry-off", type=lambda x: int(x, 0), default=None)
    ap.add_argument("--bss-size", type=lambda x: int(x, 0), default=None)
    ap.add_argument("--min-ver", type=lambda x: int(x, 0), default=0x0270)
    ap.add_argument("--max-ver", type=lambda x: int(x, 0), default=0x0290)
    ap.add_argument("--name", default="luminol_mod")
    ap.add_argument("--flags", type=lambda x: int(x, 0), default=0)
    args = ap.parse_args()

    if args.inspect:
        return inspect_luminol(args.inspect)

    if not args.input or not args.output:
        ap.error("--input and --output are required unless using --inspect")

    load_addr = WIN0[0]
    entry_off = 1
    bss_size = 0
    if args.elf:
        load_addr, entry_off, bss_size = query_elf_info(args.elf)
    if args.load_addr is not None:
        load_addr = args.load_addr
    if args.entry_off is not None:
        entry_off = args.entry_off
    if args.bss_size is not None:
        bss_size = args.bss_size

    payload = open(args.input, "rb").read()
    blob = pack_luminol(
        payload=payload,
        load_addr=load_addr,
        entry_offset=entry_off,
        bss_size=bss_size,
        min_ver=args.min_ver,
        max_ver=args.max_ver,
        name=args.name,
        flags=args.flags,
    )
    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    with open(args.output, "wb") as f:
        f.write(blob)
    return inspect_luminol(args.output)


if __name__ == "__main__":
    sys.exit(main())

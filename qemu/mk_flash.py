#!/usr/bin/env python3
"""Build a NAND image for the pvc03v machine model.

The real dump (output/s5_flash_A_0_2MB.bin) contains 1024 physical pages of
2112 bytes: 512 data + 22 spare, then three 512+14 chunks.  Pages 0..255
cover loader1 (four copies), the loader2 header/body and image3, so they are
copied verbatim.  From logical page 256 onward the image is program.bin.

Usage:
    python3 qemu/mk_flash.py [-o output/qemu/flash.bin]
"""
import argparse
import os
import struct
import sys

PAGE_DATA = 2048
PAGE_PHYS = 2112
PROGRAM_PAGE = 256
BLOCK0_SPARE = 22
BLOCK_SPARE = 14


def logical_page(program: bytes, page: int) -> bytes:
    off = page * PAGE_DATA
    data = program[off:off + PAGE_DATA]
    if len(data) < PAGE_DATA:
        data += b"\xff" * (PAGE_DATA - len(data))
    return data


def program_phys_page(program: bytes, page: int) -> bytes:
    data = logical_page(program, page)
    out = bytearray()
    # Block 0: the real dump uses 0x59 as the marker byte in the first spare
    # byte for program pages.  The rest is ECC/reserved; leave it erased.
    out += data[0:512]
    out += bytes([0x59, 0xFF, 0x00, 0x00]) + b"\xff" * (BLOCK0_SPARE - 4)
    for b in range(1, 4):
        out += data[b * 512:(b + 1) * 512]
        out += b"\xff" * BLOCK_SPARE
    assert len(out) == PAGE_PHYS
    return bytes(out)


def main() -> int:
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser()
    ap.add_argument("--dump", default=os.path.join(root, "output",
                                                  "s5_flash_A_0_2MB.bin"))
    ap.add_argument("--program", default=os.path.join(root, "output",
                                                      "decrypted",
                                                      "program.bin"))
    ap.add_argument("-o", "--out", default=os.path.join(root, "output", "qemu",
                                                        "flash.bin"))
    args = ap.parse_args()

    with open(args.dump, "rb") as f:
        dump = f.read()
    with open(args.program, "rb") as f:
        program = f.read()

    boot_pages = dump[:PROGRAM_PAGE * PAGE_PHYS]
    if len(boot_pages) != PROGRAM_PAGE * PAGE_PHYS:
        print(f"dump is too small: {len(dump)} bytes", file=sys.stderr)
        return 1

    total_program_pages = (len(program) + PAGE_DATA - 1) // PAGE_DATA
    out = bytearray(boot_pages)
    for page in range(PROGRAM_PAGE, PROGRAM_PAGE + total_program_pages):
        out += program_phys_page(program, page)

    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "wb") as f:
        f.write(out)

    print(f"flash: {len(out)} bytes, {len(out) // PAGE_PHYS} pages")
    print(f"  loader1 pages 0..7, loader2 pages 8..26, image3 pages 27..")
    print(f"  program pages {PROGRAM_PAGE}..{PROGRAM_PAGE + total_program_pages - 1}"
          f" ({len(program)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

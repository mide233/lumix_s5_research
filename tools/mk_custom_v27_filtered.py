#!/usr/bin/env python3
"""Build a complete custom V2.7 UPD without loader1/loader2/loader3.

The official V2.9 container is used as the source of every entry.  The three
boot loaders are dropped because the emulated NAND controller does not yet
implement the 0xfe/0xfc boot-block write commands, and an update must leave
the resident V2.90 loaders untouched.  Program and osdover are replaced with
the V2.7 patched plaintext blobs.  The table is rebuilt with new tags, count,
payload length, SHA-256 values, and CRC32.
"""
import argparse
import hashlib
import struct
import zlib
from pathlib import Path

ROOT = Path("/work")
OFFICIAL = ROOT / "official_firmware/S5___V29.bin"
OUT = ROOT / "output/custom_v27/MC801_full_noloaders.upd"
PROGRAM = ROOT / "output/custom_v27/decrypted_mod/program.bin"
OSDOVER = ROOT / "output/custom_v27/decrypted_mod/osdover.bin"

PAYLOAD = 0x200
DATA_START_REL = 0x1400
TABLE_REL = 0xEC
STRIDE = 0x5C
NAME = 0
TAG = 0x0C
LENGTH = 0x10
FLASH_OFF = 0x14
FLAGS = 0x18
SHA = 0x1C
IV = 0x3C
DROP = {"loader1", "loader2", "loader3"}


def u32(b, off):
    return struct.unpack_from("<I", b, off)[0]


def put32(b, off, value):
    struct.pack_into("<I", b, off, value)


def parse_entries(data):
    count = u32(data, 0x2E8)
    start = u32(data, 0x2E0) + PAYLOAD
    entries = []
    off = start
    for idx in range(count):
        eoff = 0x2EC + idx * STRIDE
        name = data[eoff:eoff + 16].split(b"\0", 1)[0].decode()
        length = u32(data, eoff + LENGTH)
        entries.append({
            "name": name,
            "off": eoff,
            "payload": off,
            "length": length,
            "flash_off": u32(data, eoff + FLASH_OFF),
        })
        off += length
    if off != len(data):
        raise SystemExit("official payload end 0x%x != file size 0x%x" %
                         (off, len(data)))
    return count, entries


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--official", type=Path, default=OFFICIAL)
    ap.add_argument("--out", type=Path, default=OUT)
    ap.add_argument("--version", type=lambda x: int(x, 0), default=0x0270)
    args = ap.parse_args()

    data = bytearray(args.official.read_bytes())
    count, entries = parse_entries(data)
    print("official entries:", count)

    replacements = {
        "program": PROGRAM.read_bytes(),
        "osdover": OSDOVER.read_bytes(),
    }
    for name, blob in replacements.items():
        ent = next((e for e in entries if e["name"] == name), None)
        if ent is None:
            raise SystemExit("missing entry %s" % name)
        if len(blob) != ent["length"]:
            raise SystemExit("%s is 0x%x, expected 0x%x" %
                             (name, len(blob), ent["length"]))

    kept = [e for e in entries if e["name"] not in DROP]
    total = sum(e["length"] for e in kept)
    payload = bytearray(DATA_START_REL)
    header = bytearray(data[:PAYLOAD])

    # The sealed-container marker at payload[0] stays zero.  The mirror
    # header is filled after its version and payload length are final.
    struct.pack_into("<III", payload, 0xE0, DATA_START_REL, total, len(kept))

    cur = DATA_START_REL
    for idx, ent in enumerate(kept):
        eoff = TABLE_REL + idx * STRIDE
        raw = bytearray(data[ent["off"]:ent["off"] + STRIDE])
        if ent["name"] in replacements:
            blob = replacements[ent["name"]]
            put32(raw, FLAGS, 2)
            raw[SHA:SHA + 32] = hashlib.sha256(blob).digest()
            raw[IV:IV + 16] = b"\0" * 16
        else:
            blob = data[ent["payload"]:ent["payload"] + ent["length"]]
        put32(raw, TAG, cur)
        payload[eoff:eoff + STRIDE] = raw
        payload += blob
        cur += len(blob)
        print("keep %-12s len=0x%07x off=0x%08x flags=%d" %
              (ent["name"], len(blob), ent["flash_off"], u32(raw, FLAGS)))

    struct.pack_into("<H", header, 0x1C, args.version)
    struct.pack_into("<H", header, 0x1E, args.version)
    struct.pack_into("<IIIIII", header, 0x28,
                     0, 3, 0, 3, 0x200, len(payload))
    payload[0xA0:0xE0] = header[:0x40]
    put32(header, 0x40, 0)
    put32(header, 0x40, zlib.crc32(payload) & 0xFFFFFFFF)

    out = header + payload
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(out)
    print("wrote %s (%d B, %d entries, crc 0x%08x)" %
          (args.out, len(out), len(kept), u32(header, 0x40)))


if __name__ == "__main__":
    main()

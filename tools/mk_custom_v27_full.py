#!/usr/bin/env python3
"""Build a complete V2.7 update container from the official V2.9 UPD.

Rather than shipping only program/osdover (which leaves the rest of the
partitions erased by the updater), start from the official 48-entry V2.9
container and substitute exactly two entries:

  * program  -> patched V2.7 program image (plaintext)
  * osdover  -> patched menu-text image  (plaintext)

All other entries keep their original encrypted payload, flags, IV and SHA.
The result is an unsigned (signature-skip) but otherwise complete container,
so the official updater restores storage/postboot/EEPROM/templates as well.
"""
import argparse
import hashlib
import struct
import zlib
from pathlib import Path

ROOT = Path("/work")
OFFICIAL = ROOT / "official_firmware/S5___V29.bin"
PATCHED = ROOT / "output/custom_v27/decrypted_mod"
OUT = ROOT / "output/custom_v27/MC801_full.upd"

PAYLOAD = 0x200
MIRROR = 0x2A0
DATA_START = 0x1600
TABLE = 0x2EC
COUNT = 48
STRIDE = 0x5C

NAME = 0
TAG = 0x0C
LENGTH = 0x10
FLASH_OFF = 0x14
FLAGS = 0x18
SHA = 0x1C
IV = 0x3C

SUBSTITUTE = {
    "program": PATCHED / "program.bin",
    "osdover": PATCHED / "osdover.bin",
}


def u32(buf, off):
    return struct.unpack_from("<I", buf, off)[0]


def put32(buf, off, value):
    struct.pack_into("<I", buf, off, value)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--official", type=Path, default=OFFICIAL)
    ap.add_argument("--out", type=Path, default=OUT)
    ap.add_argument("--version", type=lambda s: int(s, 0), default=0x0270)
    args = ap.parse_args()

    data = bytearray(args.official.read_bytes())
    if data[:4] != b"UPD\0":
        raise SystemExit("not a UPD container: %s" % args.official)

    count = u32(data, TABLE - 4)
    if count != COUNT:
        raise SystemExit("unexpected entry count %d" % count)

    entries = []
    payload_off = DATA_START
    for i in range(count):
        off = TABLE + i * STRIDE
        name = data[off:off + 16].split(b"\0", 1)[0].decode("ascii")
        length = u32(data, off + LENGTH)
        entries.append({
            "name": name,
            "off": off,
            "length": length,
            "payload": payload_off,
        })
        payload_off += length

    end = payload_off
    if end != len(data):
        raise SystemExit("entry lengths end at 0x%x, file is 0x%x" %
                         (end, len(data)))

    old_crc = u32(data, 0x40)
    calc_crc = zlib.crc32(data[PAYLOAD:]) & 0xFFFFFFFF
    print("entry count:", count)
    print("payload end: 0x%x" % end)
    print("header crc: 0x%08x computed: 0x%08x" % (old_crc, calc_crc))

    for name, path in SUBSTITUTE.items():
        ent = next((e for e in entries if e["name"] == name), None)
        if ent is None:
            raise SystemExit("missing entry %s" % name)
        blob = path.read_bytes()
        if len(blob) != ent["length"]:
            raise SystemExit("%s is 0x%x bytes, entry expects 0x%x" %
                             (name, len(blob), ent["length"]))
        data[ent["payload"]:ent["payload"] + ent["length"]] = blob
        put32(data, ent["off"] + FLAGS, 2)
        data[ent["off"] + SHA:ent["off"] + SHA + 32] = \
            hashlib.sha256(blob).digest()
        data[ent["off"] + IV:ent["off"] + IV + 16] = b"\0" * 16
        print("substituted %-10s off=0x%08x len=0x%x sha=%s" %
              (name, ent["payload"], ent["length"],
               hashlib.sha256(blob).hexdigest()[:16]))

    # Primary header version and its mirrored copy at payload+0xA0.
    for base in (0, MIRROR):
        struct.pack_into("<H", data, base + 0x1C, args.version)
        struct.pack_into("<H", data, base + 0x1E, args.version)

    put32(data, 0x40, 0)
    crc = zlib.crc32(data[PAYLOAD:]) & 0xFFFFFFFF
    put32(data, 0x40, crc)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(data)
    print("wrote %s (%d bytes), crc 0x%08x" %
          (args.out, len(data), crc))


if __name__ == "__main__":
    main()

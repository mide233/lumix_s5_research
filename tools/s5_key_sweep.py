#!/usr/bin/env python3
"""Read-only AES key sweep over camera physical memory.

Uses the known music plaintext/ciphertext pair to test every 16-byte window
as an AES-128 key (CBC, per-partition IV). No writes are performed.

Usage:
  /opt/venv/bin/python tools/s5_key_sweep.py
  /opt/venv/bin/python tools/s5_key_sweep.py --start 0x0C000000 --end 0x0D000000
"""
import argparse
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s5svc_linux as S
from Crypto.Cipher import AES

FW = "official_firmware/S5___V29.bin"
MUSIC_OFF = 0x1EA1600
MUSIC_IV = bytes.fromhex("32cf8c97d1b5cf482a10bce227f8ef70")
PLAIN = "analysis/k32/music_v29_plain.bin"

# Default ranges: RAM regions not yet covered by earlier key scans.
DEFAULT_RANGES = [
    (0x0C000000, 0x0D000000),  # low RAM / update context
    (0x8E000000, 0x8F000000),  # unknown region between OSD and scratch
    (0x90000000, 0x91000000),  # above rootfs/program
    (0x86000000, 0x88000000),  # program + postboot + surrounding
    (0x80000000, 0x80200000),  # loader3/zboot/dtb
]


def xor16(a, b):
    return bytes(x ^ y for x, y in zip(a, b))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--start", type=lambda s: int(s, 0))
    ap.add_argument("--end", type=lambda s: int(s, 0))
    ap.add_argument("--settle", type=float, default=0.002)
    ap.add_argument("--stride", type=int, default=16, choices=(16, 4))
    ap.add_argument("--progress", action="store_true")
    a = ap.parse_args()

    ranges = [(a.start, a.end)] if a.start is not None and a.end is not None else DEFAULT_RANGES

    with open(FW, "rb") as f:
        f.seek(MUSIC_OFF)
        ct = f.read(32)
    with open(PLAIN, "rb") as f:
        pt = f.read(32)
    if ct[:16] == pt[:16]:
        raise SystemExit("music plaintext/ciphertext unexpectedly equal")

    # CBC: P1 = Dec(C1) XOR IV  =>  Dec(C1) = P1 XOR IV
    target1 = xor16(pt[:16], MUSIC_IV)
    target2 = xor16(pt[16:32], ct[:16])

    svc = S.Service(settle=a.settle)
    t0 = time.time()
    total = sum(e - s for s, e in ranges)
    done = 0
    hits = []
    try:
        for start, end in ranges:
            print("scan 0x%08X..0x%08X" % (start, end), flush=True)
            for base in range(start, end, 0x400):
                try:
                    blk = S.read_bytes(svc, base, 0x400)
                except Exception as e:
                    print("  read error at 0x%08X: %s" % (base, e), flush=True)
                    raise
                for off in range(0, 0x400 - 16 + 1, a.stride):
                    key = blk[off:off + 16]
                    if key == b"\x00" * 16 or key == b"\xff" * 16:
                        continue
                    try:
                        dec = AES.new(key, AES.MODE_ECB).decrypt(ct[:16])
                    except Exception:
                        continue
                    if dec == target1:
                        key2 = blk[off:off + 32]
                        ok2 = False
                        if len(key2) == 32:
                            dec2 = AES.new(key2, AES.MODE_ECB).decrypt(ct[16:32])
                            ok2 = (dec2 == target2)
                        hits.append((base + off, key.hex(), ok2))
                        print("HIT 0x%08X key=%s second_block=%s" % (base + off, key.hex(), ok2), flush=True)
                done += 0x400
                if a.progress and (done // 0x400) % 256 == 0:
                    dt = time.time() - t0
                    pct = 100.0 * done / total if total else 0
                    print("  %5.1f%%  %.2f MiB  %.0f KiB/s" % (pct, done / 1048576.0, done / 1024.0 / max(dt, 1e-6)), flush=True)
    finally:
        try:
            svc.close()
        except Exception:
            pass

    print("done in %.1fs; hits=%d" % (time.time() - t0, len(hits)))
    for addr, key, ok2 in hits:
        print("0x%08X %s second=%s" % (addr, key, ok2))
    if not hits:
        print("no AES-128 key candidate in scanned ranges")


if __name__ == "__main__":
    main()

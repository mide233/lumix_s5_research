#!/usr/bin/env python3
"""Build a SD-sideload SFX-patcher LUMIX.BIN (sfx_patch.c + embedded PCM).

Input : --wav file.wav (44100 Hz mono 16-bit) or --pcm raw.pcm --bytes N,
        or --synth for a built-in 0.5s two-tone chime.
Output: flat binary = code (padded to 0x800) + PCM at offset 0x800.
        The code patches sound-table entries for each id in --ids
        (default: 1 = half-press focus sound, the only ID verified live).

The binary contract (from fat_load): linked at 0x86382000, Thumb C,
returns via bx lr. Patched entry gets +4 = 0x06382800 (PCM VA inside the
loaded image), +0x14 = PCM byte count. Markers land at 0x8F3000A0..B0.

Usage:
  python tools/mk_sfx_bin.py --synth --ids 1 -o output/LUMIX_SFX.BIN
  python tools/mk_sfx_bin.py --wav chime.wav --ids 1,2 -o output/LUMIX_SFX.BIN
  python tools/mk_sfx_bin.py --pcm raw.pcm --bytes 88200 --ids 0 -o out.bin
"""
from __future__ import annotations

import argparse
import math
import os
import struct
import subprocess
import sys
import tempfile
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
PAYLOADS = os.path.join(HERE, "..", "notes", "repos", "Lumix_Tool", "payloads")
SRC = os.path.join(PAYLOADS, "sfx_patch.c")
CC = "/usr/bin/arm-none-eabi-gcc"
OBJCOPY = "/usr/bin/arm-none-eabi-objcopy"

OUT_BASE = 0x86382000
PCM_OFF = 0x800
PCM_VA = OUT_BASE - 0x80000000 + PCM_OFF          # 0x06382800
BUDGET = 0x2E000 - PCM_OFF - 16                    # fat_load OUT_MAX headroom
SR = 44100

LD = os.path.join(PAYLOADS, "sfx.ld")
CFLAGS = [
    "-mcpu=cortex-a7", "-mthumb", "-O2", "-nostdlib", "-ffreestanding",
    "-fno-builtin", "-fno-stack-protector", "-Wall",
    f"-T{LD}", "-Wl,-e,_start",
]


def synth_chime(nsamp: int | None = None) -> bytes:
    """0.5 s two-tone chime (E6 then B6) with exponential decay."""
    if nsamp is None:
        nsamp = SR // 2
    out = bytearray()
    for i in range(nsamp):
        t = i / SR
        if t < 0.2:
            f = 1318.5
            env = math.exp(-14.0 * t)
        else:
            f = 987.8
            env = 0.75 * math.exp(-10.0 * (t - 0.2))
        v = env * 0.6 * math.sin(2 * math.pi * f * t)
        out += struct.pack("<h", int(max(-32767, min(32767, v * 32767))))
    return bytes(out)


def read_wav(path: str) -> bytes:
    with wave.open(path, "rb") as w:
        if w.getframerate() != SR:
            raise SystemExit(f"wav must be {SR} Hz (got {w.getframerate()}); resample first")
        if w.getnchannels() != 1:
            raise SystemExit(f"wav must be mono (got {w.getnchannels()})")
        if w.getsampwidth() != 2:
            raise SystemExit(f"wav must be 16-bit (got {w.getsampwidth()})")
        return w.readframes(w.getnframes())


def build(pcm: bytes, ids: list[int]) -> bytes:
    if len(pcm) % 2:
        pcm += b"\x00"
    if len(pcm) > BUDGET:
        raise SystemExit(f"PCM {len(pcm)} B over budget {BUDGET} B")
    ids = [i for i in ids if 0 <= i <= 27]
    if not ids:
        raise SystemExit("no valid ids (0..27)")

    with tempfile.TemporaryDirectory(dir=os.path.join(ROOT, "output")) as td:
        ids_h = os.path.join(td, "ids.h")
        with open(ids_h, "w") as f:
            f.write("static const unsigned char g_ids[] = {%s};\n" % ",".join(map(str, ids)))
        elf = os.path.join(td, "sfx.elf")
        binf = os.path.join(td, "sfx.bin")
        cmd = [CC, *CFLAGS, f"-I{td}",
               f"-DPCM_BYTES={len(pcm)}", SRC, "-o", elf]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            sys.stderr.write(r.stderr)
            raise SystemExit("gcc failed")
        subprocess.run([OBJCOPY, "-O", "binary", elf, binf], check=True)
        code = open(binf, "rb").read()
        if len(code) > PCM_OFF:
            raise SystemExit(f"code {len(code)} B exceeds slot {PCM_OFF:#x}")
        # sanity: entry must be push {r0-r3,ip,lr}, narrow 0xB5F1 or wide 0xE92D
        hw0 = struct.unpack_from("<H", code, 0)[0]
        if hw0 not in (0xB5F1, 0xE92D):
            raise SystemExit(f"unexpected entry {hw0:#06x} (want push {{r0-r3,ip,lr}})")
        return code + b"\x00" * (PCM_OFF - len(code)) + pcm


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--wav", help="44100 Hz mono 16-bit WAV")
    g.add_argument("--pcm", help="raw signed 16-bit LE PCM (pair with --bytes)")
    g.add_argument("--synth", action="store_true", help="built-in 0.5s chime")
    ap.add_argument("--bytes", type=int, help="PCM byte count for --pcm")
    ap.add_argument("--ids", default="1",
                    help="comma-separated sound-table ids to patch (default 1)")
    ap.add_argument("-o", "--out", default="output/LUMIX_SFX.BIN")
    a = ap.parse_args()

    if a.synth:
        pcm = synth_chime()
    elif a.wav:
        pcm = read_wav(a.wav)
    else:
        if not a.pcm or not a.bytes:
            raise SystemExit("--pcm requires --bytes")
        pcm = open(a.pcm, "rb").read(a.bytes)

    ids = [int(x) for x in a.ids.split(",") if x.strip() != ""]
    blob = build(pcm, ids)

    os.makedirs(os.path.dirname(a.out) or ".", exist_ok=True)
    with open(a.out, "wb") as f:
        f.write(blob)

    n = len(pcm) // 2
    print(f"wrote {a.out} ({len(blob)} B: code slot {PCM_OFF:#x} + PCM {len(pcm)} B = {n} samples ~{n/SR:.2f}s)")
    print(f"  ids patched   : {ids}")
    print(f"  table +4 gets : {PCM_VA:#010x}   +0x14 gets : {len(pcm)}")
    print(f"  markers       : 0x8F3000A0 magic/count, A8 orig +4 of first id, AC bytes, B0 VA")
    print("  on-card name  : LUMIX.BIN (fat_load searches 8.3 'LUMIX     BIN')")


if __name__ == "__main__":
    main()

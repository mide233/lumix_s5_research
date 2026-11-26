#!/usr/bin/env python3
"""M4b acceptance: cold boot a custom V2.7 image from NAND.

`output/custom_v27/flash_v27.bin` is a 132 MiB QEMU NAND image built by
`tools/mk_custom_v27.py`: baseline boot loaders/resources plus the patched
V2.7 program at physical page 256.  This test boots it without any host
`-device loader`, using the machine's boot-ROM assist to pull program from
NAND.  The program version word at VA 0x863B0000 is read back through QMP
to prove the V2.7 program actually executed.

Pass criteria:
  * QEMU exits 0 and UART output is present
  * screenshot is the 960x640 UI
  * preload log names NAND page 256
  * program version at 0x863B0000 is 0x0270
  * baseline NAND SHA256 is unchanged

Artifacts: /tmp/m4b_v27*; requires output/custom_v27/flash_v27.bin.
"""
from __future__ import annotations

import hashlib
import json
import os
import struct
import subprocess
import sys

ROOT = "/work"
TOOL = os.path.join(ROOT, "tools/s5_qemu_run.py")
BASELINE = os.path.join(ROOT, "output/qemu/flash_full.bin")
CUSTOM = os.path.join(ROOT, "output/custom_v27/flash_v27.bin")
BASE_SHA = "64a4b904bfe5fc4996d5d9e8b17c085e3f83d15d1d88fd360ea3cf8932892b0b"
TAG = "m4b_v27"
PNG = "/tmp/s5_%s.png" % TAG
ERR = "/tmp/s5_%s.err" % TAG
VER = "/tmp/%s_v27ver.bin" % TAG


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    failures = []

    def check(name, cond, detail=""):
        print(("PASS " if cond else "FAIL ") + name +
              (" " + detail if detail else ""))
        if not cond:
            failures.append(name)

    check("baseline before", sha256(BASELINE) == BASE_SHA)
    check("custom flash exists", os.path.exists(CUSTOM), CUSTOM)
    if not os.path.exists(CUSTOM):
        return 1
    for path in (PNG, ERR, VER):
        try:
            os.unlink(path)
        except FileNotFoundError:
            pass

    cmd = [
        sys.executable, TOOL, "--tag", TAG, "--seconds", "50",
        "--no-program-loader",
        "--env", "PVC03V_NAND_BOOT=1",
        "--env", "PVC03V_FLASH=" + CUSTOM,
        "--pmem", "0x863B0000:0x40:v27ver.bin",
    ]
    proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True,
                          timeout=180)
    check("driver rc", proc.returncode == 0,
          "rc=%d stderr=%s" % (proc.returncode, proc.stderr[-200:]))

    result = None
    for line in proc.stdout.splitlines():
        if line.strip().startswith("{"):
            try:
                result = json.loads(line)
            except json.JSONDecodeError:
                pass
    check("driver JSON", result is not None, proc.stdout[-200:])
    if result is None:
        return 1

    check("QEMU exit", result.get("rc") == 0, "rc=%s" % result.get("rc"))
    check("UART present", result.get("uart_bytes", 0) >= 60000,
          "uart_bytes=%s" % result.get("uart_bytes"))
    check("stderr small", result.get("stderr_bytes", 0) <= 512,
          "stderr_bytes=%s" % result.get("stderr_bytes"))

    err = open(ERR, "rb").read().decode(errors="replace")
    check("preload page 256",
          "preloaded program" in err and "NAND page 256" in err,
          err.strip().replace("\n", " | "))

    from PIL import Image
    im = Image.open(PNG).convert("RGB")
    ncolors = len(im.getcolors(1 << 20))
    check("UI screenshot", im.size == (960, 640) and ncolors >= 10,
          "size=%s colors=%d" % (im.size, ncolors))

    data = open(VER, "rb").read(4)
    check("V2.7 program executed", len(data) == 4 and
          struct.unpack("<H", data[:2])[0] == 0x0270,
          "bytes=%s" % data.hex())
    check("baseline unchanged", sha256(BASELINE) == BASE_SHA)

    if failures:
        print("M4b FAIL: " + ", ".join(failures))
        return 1
    print("M4b PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())

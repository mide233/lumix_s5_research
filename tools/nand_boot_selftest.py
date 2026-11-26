#!/usr/bin/env python3
"""M4a acceptance: cold boot with the program sourced from NAND.

Boots the official loader1 chain without the host `-device loader` for
program, with PVC03V_NAND_BOOT=1.  The machine boot-ROM assist extracts
the program payload from NAND page 256 into guest RAM at 0x86280000.

The test also restores image3's real NAND probe entry (the baseline
flash replaces it with a bring-up stub at flash offset 0x13F6C), so the
full image3 scan path runs before entering program.

Pass criteria:
  * QEMU exits 0
  * UART output is present (official firmware reached its console)
  * screenshot is 960x640 with at least 10 colors (timezone wizard)
  * stderr contains the preload line and no QEMU error
  * baseline NAND SHA256 is unchanged

Artifacts: /tmp/s5_m4_nandboot.{flash,uart,err,png,qmp}
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys

ROOT = "/work"
TOOL = os.path.join(ROOT, "tools/s5_qemu_run.py")
BASELINE = os.path.join(ROOT, "output/qemu/flash_full.bin")
BASE_SHA = "64a4b904bfe5fc4996d5d9e8b17c085e3f83d15d1d88fd360ea3cf8932892b0b"
TAG = "m4_nandboot"
IMAGE = "/tmp/s5_%s.flash" % TAG
PNG = "/tmp/s5_%s.png" % TAG
ERR = "/tmp/s5_%s.err" % TAG
IMAGE3_PROBE_OFF = 0x13F6C
IMAGE3_PROBE_REAL = bytes.fromhex("2de9f041")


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
    for path in (IMAGE, PNG, ERR):
        try:
            os.unlink(path)
        except FileNotFoundError:
            pass

    # Baseline flash stubs the image3 NAND probe for bring-up.  Restore
    # the original first instruction in a private copy so the real scan
    # path runs; the baseline file itself is never touched.
    shutil.copyfile(BASELINE, IMAGE)
    with open(IMAGE, "r+b") as f:
        f.seek(IMAGE3_PROBE_OFF)
        old = f.read(4)
        f.seek(IMAGE3_PROBE_OFF)
        f.write(IMAGE3_PROBE_REAL)
    check("image3 real probe", old != IMAGE3_PROBE_REAL,
          "old=%s new=%s" % (old.hex(), IMAGE3_PROBE_REAL.hex()))

    cmd = [
        sys.executable, TOOL, "--tag", TAG, "--seconds", "60",
        "--no-program-loader",
        "--env", "PVC03V_NAND_BOOT=1",
        "--env", "PVC03V_FLASH=" + IMAGE,
    ]
    proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True,
                          timeout=180)
    check("driver rc", proc.returncode == 0,
          "rc=%d stderr=%s" % (proc.returncode, proc.stderr[-200:]))

    result = None
    for line in proc.stdout.splitlines():
        line = line.strip()
        if line.startswith("{"):
            try:
                result = json.loads(line)
            except json.JSONDecodeError:
                pass
    check("driver JSON", result is not None, proc.stdout[-200:])
    if result is None:
        return 1

    check("QEMU exit", result.get("rc") == 0, "rc=%s" % result.get("rc"))
    check("UART present", result.get("uart_bytes", 0) >= 40000,
          "uart_bytes=%s" % result.get("uart_bytes"))
    check("stderr small", result.get("stderr_bytes", 0) <= 512,
          "stderr_bytes=%s" % result.get("stderr_bytes"))

    err = open(ERR, "rb").read().decode(errors="replace")
    check("NAND preload log", "preloaded program" in err and "NAND page 256" in err,
          err.strip().replace("\n", " | "))
    check("no QEMU error", "qemu-system-arm:" not in err.replace(
        "qemu-system-arm: pvc03v.nand: preloaded", ""))

    from PIL import Image
    im = Image.open(PNG).convert("RGB")
    ncolors = len(im.getcolors(1 << 20))
    check("UI screenshot", im.size == (960, 640) and ncolors >= 10,
          "size=%s colors=%d" % (im.size, ncolors))

    check("baseline unchanged", sha256(BASELINE) == BASE_SHA)

    if failures:
        print("M4a FAIL: " + ", ".join(failures))
        return 1
    print("M4a PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())

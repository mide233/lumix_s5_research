#!/usr/bin/env python3
"""M5a acceptance: Live View test-pattern injection.

The official UI renders the Live View HUD with a transparent background
(alpha=0 in the DMP color buffer).  With `PVC03V_LIVEVIEW_TEST_PATTERN=1`
the machine fills that background with SMPTE-style bars plus a grayscale
ramp.  This is an emulator-only visual target until a real sensor/IPU
stream is modeled.

The test navigates the first-boot wizard to the Live View HUD and checks
that the bar colors appear behind the official HUD.  Baseline SHA256 must
remain unchanged.

Artifacts: /tmp/s5_m5_live_*.png/.uart/.err
"""
from __future__ import annotations

import hashlib
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from input_selftest import Runner, colors  # noqa: E402

BASELINE = "/work/output/qemu/flash_full.bin"
BASE_SHA = "64a4b904bfe5fc4996d5d9e8b17c085e3f83d15d1d88fd360ea3cf8932892b0b"
BARS = {(235, 235, 235), (235, 235, 16), (16, 235, 235), (16, 235, 16),
        (235, 16, 235), (235, 16, 16), (16, 16, 235), (16, 16, 16)}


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
    r = Runner(extra_env={"PVC03V_LIVEVIEW_TEST_PATTERN": "1"},
               prefix="m5_live")
    r.start()
    try:
        r.wait_ready()
        time.sleep(4.0)

        def press_until(button, predicate, name, attempts=3, timeout=9.0):
            im = None
            for _ in range(attempts):
                r.press(button)
                deadline = time.time() + timeout
                while time.time() < deadline:
                    time.sleep(0.8)
                    im = r.shot(name)
                    if predicate(im):
                        return im
            return im

        press_until("ret", lambda im: colors(im) > 50, "tzmap")
        press_until("ret", lambda im: 22 <= colors(im) <= 80, "clock")
        press_until("backspace",
                    lambda im: im.size == (960, 640) and colors(im) <= 20,
                    "popup")
        r.press("backspace")
        time.sleep(3.0)
        hud = r.shot("hud")

        pix = list(hud.getdata())
        bar_pixels = sum(1 for p in pix if p in BARS)
        check("Live View pattern visible",
              hud.size == (960, 640) and bar_pixels >= 2000,
              "size=%s colors=%d bar_pixels=%d"
              % (hud.size, colors(hud), bar_pixels))
        check("HUD remains rendered", colors(hud) >= 20,
              "colors=%d" % colors(hud))
    finally:
        rc = r.close()

    check("QEMU exit", rc == 0, "rc=%d" % rc)
    check("baseline unchanged", sha256(BASELINE) == BASE_SHA)

    if failures:
        print("M5a FAIL: " + ", ".join(failures))
        return 1
    print("M5a PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())

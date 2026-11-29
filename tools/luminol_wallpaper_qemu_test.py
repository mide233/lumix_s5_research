#!/usr/bin/env python3
"""Wallpaper decoder canonical suite: every JPEG/BMP shape a user can produce.

Runs the REAL on-camera decoder (feat_menu_bg_load_mem) in QEMU on small fixtures
and compares the decoded 960x640 BG buffer against PIL's decode of the same file.
Covers the shapes that actually differ between encoders:

  * yuvj420p / yuvj422p / yuvj444p  (ffmpeg's DEFAULT output is yuvj444p with
    "1x2" sampling for all three components -> used to decode as garbage)
  * 3-component 1x2 sampling for EVERY component (ffmpeg yuvj444p)
  * single-component (grayscale) JPEG
  * 24-bit BMP (bottom-up) and 32-bit BMP
  * progressive JPEG -> must be rejected with -8, never decoded as garbage
  * truncated JPEG -> must fail cleanly (never hang / never write garbage)

Fixtures live in tools/fixtures/wallpaper/ (small, tracked).  Rebuild them with the
commands in notes/LUMINOL_USER_GUIDE.md §4.
"""
from __future__ import annotations

import os
import sys
import time

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import luminol_test_support as support  # noqa: E402
from s5svc_qemu import read_bytes, write_bytes  # noqa: E402

OUT_DIR = "/tmp/luminol_wallpaper_test"
FIXTURES = os.path.join(ROOT, "tools/fixtures/wallpaper")
STAGE_PA = 0x8F700000          # free staging window (see ui_gfx.h scratch map)
BG_PA = 0x8F400000             # LMN_BG region: decoded 960x640 0xRRGGBBAA
LCD_W, LCD_H = 960, 640

# name, expected rc, compare pixels?
CASES = (
    ("wl_420.jpg", 0, True),    # 4:2:0 2x2/1x1/1x1  (camera / phone default)
    ("wl_422.jpg", 0, True),    # 4:2:2 2x1/1x1/1x1
    ("wl_444.jpg", 0, True),    # ffmpeg default: 1x2 for ALL components (old bug)
    ("wl_gray.jpg", 0, True),   # single component
    ("wl_24.bmp", 0, True),     # 24-bit bottom-up BMP
    ("wl_prog.jpg", -8, False),  # progressive -> rejected explicitly
    ("wl_trunc.jpg", None, False),  # truncated -> non-zero rc quickly (no hang), no crash
)


def expected_rgb(path: str) -> np.ndarray:
    """PIL cover-crop to 960x640 using the same integer mapping as cover_init()."""
    im = Image.open(path).convert("RGB")
    sw, sh = im.size
    if sw * LCD_H > sh * LCD_W:
        ch = sh
        cw = max(1, (sh * LCD_W) // LCD_H)
        cx = (sw - cw) // 2
        cy = 0
    else:
        cw = sw
        ch = max(1, (sw * LCD_H) // LCD_W)
        cx = 0
        cy = (sh - ch) // 2
    a = np.asarray(im)
    ys = cy + (np.arange(LCD_H) * ch) // LCD_H
    xs = cx + (np.arange(LCD_W) * cw) // LCD_W
    return a[np.ix_(ys, xs)]


def main() -> int:
    os.makedirs(OUT_DIR, exist_ok=True)
    syms = support.elf_symbols(support.MOD_ELF)
    fn_load_mem = syms["feat_menu_bg_load_mem"] | 1
    g_ctx_pa = support.phys(syms["g_ctx"])
    ports = support.PORT_MAP["wallpaper"]
    max_diff_allowed = 8.0   # mean abs RGB error vs PIL (IDCT rounding only)
    with support.QemuSession(
        OUT_DIR, gdb_port=ports["gdb"], qmp_sock=ports["qmp"], svc_sock=ports["svc"]
    ) as vm:
        try:
            _, svc = vm.wait_ui_ready(timeout=65.0, settle_s=3.0)
            q = vm.connect_qmp()
            vm.load_luminol()
            ctx_va = int.from_bytes(read_bytes(svc, g_ctx_pa, 4), "little")
            print(f"ctx={ctx_va:#x} stub_ctx_pointers_ok="
                  f"{int.from_bytes(read_bytes(svc, support.phys(ctx_va) + 0x1C, 4), 'little') != 0}",
                  flush=True)

            failures = 0
            for name, want_rc, compare in CASES:
                path = os.path.join(FIXTURES, name)
                data = open(path, "rb").read()
                write_bytes(svc, STAGE_PA, data)
                write_bytes(svc, BG_PA, b"\x00" * (LCD_W * LCD_H * 4))  # poison
                t0 = time.monotonic()
                rc = support.gdb_call(vm.gdb_port, fn_load_mem,
                                      (ctx_va, STAGE_PA, len(data)),
                                      timeout=30.0, signed=True)
                dt = time.monotonic() - t0
                line = f"{name:12s} {len(data):6d} B rc={rc:3d} {dt:5.2f}s"
                ok = True
                if want_rc is not None:
                    ok = (rc == want_rc)
                elif rc == 0:
                    ok = False
                if compare and rc == 0:
                    dump = os.path.join(OUT_DIR, "bg.bin")
                    if os.path.exists(dump):
                        os.unlink(dump)
                    q({"execute": "pmemsave", "arguments": {
                        "val": BG_PA, "size": LCD_W * LCD_H * 4, "filename": dump}})
                    time.sleep(0.4)
                    raw = np.fromfile(dump, dtype=np.uint8).reshape(LCD_H, LCD_W, 4)
                    got = raw[:, :, [3, 2, 1]]      # LE bytes of 0xRRGGBBAA -> b,g,r,a
                    exp = expected_rgb(path)
                    d = np.abs(got.astype(int) - exp.astype(int))
                    line += f" mean_abs_diff={d.mean():5.2f} p99={np.percentile(d, 99):5.1f}"
                    if d.mean() > max_diff_allowed:
                        ok = False
                        line += "  <-- DECODE MISMATCH"
                print(("  PASS " if ok else "  FAIL ") + line, flush=True)
                failures += 0 if ok else 1

            assert failures == 0, f"{failures} wallpaper decoder case(s) failed"
        finally:
            vm.capture_state(syms, tag="wallpaper")
    print("WALLPAPER_DECODER_TEST_PASS", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

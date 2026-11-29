#!/usr/bin/env python3
"""A/B pixel-compare of the Luminol Hub render between two LUMINOL.BIN builds.

Use this when touching Hub drawing code (render_main_menu / ui_gfx incremental
redraw): it replays the same key sequence on both builds in QEMU, screenshots every
step and reports per-step pixel differences.  A pure performance change must show
0 differing pixels in every step (MemDiag's own page is time-dependent and may
differ by a few pixels in its legend row).

    python3 tools/luminol_hub_render_ab.py <baseline LUMINOL.BIN> [candidate LUMINOL.BIN]

Build the baseline from git first, e.g.:
    git worktree add /tmp/wt_old <commit> && mkdir -p /tmp/wt_old/output/luminol \
        && make -C /tmp/wt_old/luminol/mod all   # -> /tmp/wt_old/output/luminol/LUMINOL.BIN
Candidate defaults to output/luminol/LUMINOL.BIN.  Screenshots: /tmp/luminol_hub_ab/{A,B}/.
Key note: use RIGHT (not SET/ret) to toggle rows; SET at row 0 can bounce out of the Hub in QEMU.
"""
from __future__ import annotations

import os
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import luminol_test_support as support  # noqa: E402

PORT = 12399
OUT_ROOT = "/tmp/luminol_hub_ab"


def capture(bin_path: str, out: str) -> None:
    os.makedirs(out, exist_ok=True)
    with support.QemuSession(out, gdb_port=PORT, qmp_sock=f"{out}/qmp.sock",
                             svc_sock=f"{out}/svc.sock") as vm:
        vm.wait_ui_ready(timeout=65.0, settle_s=3.0)
        vm.load_luminol(img_path=bin_path)
        vm.enter_live_view(f"{out}/lv.png")
        vm.open_official_menu(f"{out}/menu.png")
        vm.enter_luminol_hub(f"{out}/hl.png", f"{out}/s00_entry.png")
        n = [0]

        def shot(tag: str) -> None:
            n[0] += 1
            time.sleep(0.6)
            vm.screendump(f"{out}/s{n[0]:02d}_{tag}.png", quiet=True)

        def key(k: str, wait: float = 0.9) -> None:
            vm.send_key(k, hold_ms=380, wait_s=wait)

        key("down"); key("down"); shot("down2")
        key("up"); shot("up1")
        key("up"); key("up"); shot("row0")
        key("right"); shot("mute_on")
        key("right"); shot("mute_off")
        vm.hub_select_row(6); shot("row6")
        key("right"); shot("pm_right")
        key("left"); key("left"); shot("pm_left2")
        vm.hub_select_row(7); shot("row7")
        vm.hub_select_row(5); key("right", 3.0); shot("memdiag")      # sub-page
        key("backspace", 2.0); shot("memdiag_back_full")               # full redraw after return
        key("down"); shot("after_full_down")                           # incremental again


def compare(dir_a: str, dir_b: str) -> int:
    from PIL import Image, ImageChops
    bad = 0
    for name in sorted(os.listdir(dir_a)):
        if not (name.startswith("s") and name.endswith(".png")):
            continue
        pb = os.path.join(dir_b, name)
        if not os.path.exists(pb):
            print(f"{name:28s} MISSING in candidate")
            bad += 1
            continue
        a = Image.open(os.path.join(dir_a, name)).convert("RGB")
        b = Image.open(pb).convert("RGB")
        diff = ImageChops.difference(a, b)
        bbox = diff.getbbox()
        n = sum(1 for px in diff.get_flattened_data() if px != (0, 0, 0)) if bbox else 0
        flag = "" if n == 0 else ("  (memdiag legend, time-dependent)" if "memdiag" == name[4:-4] else "  <-- DIFF")
        if n and "memdiag" != name[4:-4]:
            bad += 1
        print(f"{name:28s} diff_px={n:6d} bbox={bbox}{flag}")
    return bad


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    base = sys.argv[1]
    cand = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "output/luminol/LUMINOL.BIN")
    a_dir, b_dir = os.path.join(OUT_ROOT, "A"), os.path.join(OUT_ROOT, "B")
    capture(base, a_dir)
    capture(cand, b_dir)
    bad = compare(a_dir, b_dir)
    print("HUB_RENDER_AB_PASS" if bad == 0 else f"HUB_RENDER_AB_FAIL ({bad} differing steps)")
    return 1 if bad else 0


if __name__ == "__main__":
    raise SystemExit(main())

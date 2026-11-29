#!/usr/bin/env python3
"""Minimal, hypothesis-specific Luminol repro probes (default iteration entry).

Deliberately *not* canonical acceptance tests.  Each probe answers one question
as fast as QEMU allows and always captures guest forensics in ``<out_dir>/guest/``:
  p6 (default): load module, write built-in CINEWARM preset, install LUT hook,
                bake one 324x8 NV16 frame, verify telemetry + sentinel + restore.
  p5:           load module, enter Control Center, Save & Exit, capture official
                menu frame and verify mean / unique colours / key pixels.
"""
from __future__ import annotations

import argparse
import os
import struct
import sys
import time
import traceback

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import luminol_test_support as support  # noqa: E402
from s5svc_qemu import read_bytes, write_bytes  # noqa: E402


def _p6(out_dir: str) -> int:
    import luminol_phase6_lut_qemu_test as p6

    gdb_port = support.PORT_MAP["minimal-p6"]["gdb"]
    p6.OUT_DIR = out_dir
    p6.GDB_PORT = gdb_port
    syms = support.elf_symbols(support.MOD_ELF)
    p6.syms = syms

    with support.QemuSession(out_dir, gdb_port=gdb_port, serial_log=True) as vm:
        try:
            svc = vm.wait_svc_ready(timeout=60.0, settle_s=3.0)
            print(f"ready; private flash={vm.flash_path}", flush=True)
            vm.load_luminol()

            ctx = support.read_u32(svc, syms["g_ctx"])
            g_cfg = syms["g_cfg"]
            print(f"ctx={ctx:#x} g_cfg={g_cfg:#x}", flush=True)

            hook0 = struct.unpack("<2H", read_bytes(svc, support.phys(p6.LUT_HOOK_VA), 4))
            play0 = support.read_u16(svc, p6.LUT_PLAY_VA)
            assert hook0 == (0xE92D, 0x43F0) and play0 == 0xD013, f"stock mismatch: {hook0} {play0:#x}"

            sent_va = p6.SLOT_BASE + 1 * p6.SLOT_SIZE + p6.SLOT_SENTINEL_OFF
            sent_before = support.read_u16(svc, sent_va)
            ret = support.gdb_call(gdb_port, syms["feat_lut_write_preset"], (ctx, 1, 0), signed=True)
            sent_after = support.read_u16(svc, sent_va)
            slot1_magic = support.read_u32(svc, p6.SLOT_BASE + 1 * p6.SLOT_SIZE)
            print(f"preset CINEWARM -> slot1 ret={ret} sentinel={sent_before:#x}->{sent_after:#x} "
                  f"magic={slot1_magic:#x}", flush=True)
            assert ret == 0 and sent_after == sent_before and slot1_magic == 0x0001BEEF

            p6.set_cfg(svc, g_cfg, enable=1, mode=0, play_fix=0)
            ret = p6.apply_lut(svc, ctx, g_cfg)
            hook1 = bytes(read_bytes(svc, support.phys(p6.LUT_HOOK_VA), 4))
            play1 = support.read_u16(svc, p6.LUT_PLAY_VA)
            print(f"apply ret={ret} hook={hook1.hex()} play={play1:#x}", flush=True)
            assert ret == 0 and play1 == 0xE013 and hook1 != bytes.fromhex("2de9f043")

            y_frame, uv_frame = p6.make_frame()
            write_bytes(svc, support.phys(p6.LUT_VA_MON_VA), struct.pack("<I", 1))
            write_bytes(svc, support.phys(p6.LUT_VA_ID_VA), struct.pack("<I", 1))
            p6.put_frame(svc, y_frame, uv_frame)
            support.gdb_call(gdb_port, p6.LUT_HOOK_VA, (p6.DESC_PA,), stop_pc=0x068243C4)
            got_y = read_bytes(svc, p6.FRAME_Y_PA, len(y_frame))
            got_uv = read_bytes(svc, p6.FRAME_UV_PA, len(uv_frame))
            t = p6.read_telemetry(svc)
            print(f"frame telemetry magic={t[0]:#x} calls={t[1]} baked={t[3]} "
                  f"is_bw={t[10]} Y_changed={got_y != y_frame} UV_changed={got_uv != uv_frame}",
                  flush=True)
            assert t[0] == 0x4C55543B and t[1] >= 1 and (got_y != y_frame or got_uv != uv_frame)

            p6.set_cfg(svc, g_cfg, enable=0)
            ret = p6.apply_lut(svc, ctx, g_cfg)
            hook2 = struct.unpack("<2H", read_bytes(svc, support.phys(p6.LUT_HOOK_VA), 4))
            play2 = support.read_u16(svc, p6.LUT_PLAY_VA)
            print(f"restore ret={ret} hook={hook2} play={play2:#x}", flush=True)
            assert ret == 0 and hook2 == (0xE92D, 0x43F0) and play2 == 0xD013

            print("MINIMAL_REPRO_PASS phase=p6", flush=True)
            return 0
        finally:
            vm.capture_state(syms, tag="minimal-p6")


def _p5(out_dir: str) -> int:
    import luminol_phase5_qemu_test as p5

    gdb_port = support.PORT_MAP["minimal-p5"]["gdb"]
    p5.OUT_DIR = out_dir
    syms = support.elf_symbols(support.MOD_ELF)

    with support.QemuSession(out_dir, gdb_port=gdb_port, serial_log=True) as vm:
        try:
            qmp_cmd, _ = vm.wait_ui_ready(timeout=90.0, settle_s=2.0)
            print(f"ready; private flash={vm.flash_path}", flush=True)
            vm.load_luminol()

            vm.enter_live_view("repro_liveview.png")
            vm.open_official_menu("repro_mainmenu.png")
            vm.enter_luminol_hub("repro_highlight.png", "repro_cc.png")

            # Hub row 0: toggle Focus Beep Mute, then BACK -> saves to SD.
            # (The "Save & Exit" row no longer exists; BACK is the save point.)
            vm.send_key("ret", hold_ms=400, wait_s=1.0)
            vm.send_key("backspace", hold_ms=500, wait_s=3.5)
            p5.wait_for_official_menu_frame(qmp_cmd, "p5_8d_repro.png")

            stats = support.image_stats(os.path.join(out_dir, "p5_8d_repro.png"))
            print("p5_8d stats:", stats, flush=True)
            assert not stats.get("error"), f"p5_8d stats failed: {stats.get('error')}"
            assert stats["mean_all"] >= 10.0, f"p5_8d looks like an error dialog: {stats}"

            print("MINIMAL_REPRO_PASS phase=p5", flush=True)
            return 0
        finally:
            vm.capture_state(syms, tag="minimal-p5")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--phase", choices=("p5", "p6"), default="p6")
    ap.add_argument("--out-dir", default=None)
    args = ap.parse_args()
    out_dir = args.out_dir or os.path.join(
        "/tmp", f"luminol_repro_{args.phase}_{time.strftime('%Y%m%d-%H%M%S')}"
    )
    os.makedirs(out_dir, exist_ok=True)
    print(f"minimal repro phase={args.phase} out_dir={out_dir}", flush=True)
    try:
        return _p6(out_dir) if args.phase == "p6" else _p5(out_dir)
    except Exception:
        print("\nMINIMAL_REPRO_FAIL", flush=True)
        traceback.print_exc()
        print(f"evidence kept in {out_dir}", flush=True)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())

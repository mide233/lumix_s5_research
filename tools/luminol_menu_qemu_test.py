#!/usr/bin/env python3
"""Phase 4 end-to-end QEMU pvc03v verification of Luminol Control Center + eep_ow.

Verifies:
  1. Luminol Stub loads output/luminol/LUMINOL.BIN (mod_luminol_menu) via luminol_run_mem.
  2. OnlineManual_Enter (0x068A35A6) is hooked and opens the 960x640 FDL Control Center.
  3. Navigating Hub UI toggles Focus Beep Mute (slot 0 addr -> silent PCM, size kept).
  4. BACK writes a valid v1 LMCF record to SD (0 NAND, shadow untouched) while
     strictly preserving sentinel 0xDF19 @ 0x062BA1FE.
"""
from __future__ import annotations

import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import luminol_test_support as support  # noqa: E402
from luminol_test_support import qmp_connect, send_key, screendump_png  # noqa: F401,E402
from s5svc_qemu import read_bytes  # noqa: E402

SOUND_TBL_PA = 0x86E35100
HOOK_PA = 0x868A35A6
OUT_DIR = "/tmp/s5_lmn_menu_verify"


def main() -> int:
    ports = support.PORT_MAP["menu"]
    syms = support.elf_symbols(support.MOD_ELF)
    with support.QemuSession(
        OUT_DIR,
        gdb_port=ports["gdb"],
        qmp_sock=ports["qmp"],
        svc_sock=ports["svc"],
        flash_path="/tmp/p5_menu_verify/flash_full.bin",
        extra_env={"PVC03V_DMP_TRACE": "1"},
    ) as vm:
        try:
            print("Launching QEMU pvc03v (program_v20_luminol.bin)...", flush=True)
            _, svc = vm.wait_ui_ready(timeout=90.0, settle_s=2.0)

            # 1. Load & execute LUMINOL.BIN
            d = vm.load_luminol()
            print(
                f"  luminol_run_mem status={d['status']:#x} mod_rc={d['mod_rc']:#x} "
                f"name={d['mod_name']!r} r0={d['reserved'][0]:#x} r1={d['reserved'][1]}",
                flush=True,
            )
            assert d["reserved"][0] == 0x554E4D4C, f"Expected 'LMNU', got {d['reserved'][0]:#x}"

            hook_bytes = read_bytes(svc, HOOK_PA, 10)
            sent_before = support.read_u16(svc, support.EEP_SENTINEL_PA)
            shadow_before = read_bytes(svc, support.EEP_PA, 64)
            print(f"  0x068A35A6 patched bytes: {hook_bytes.hex()}", flush=True)
            print(f"  eep_ow sentinel @ 0x062BA1FE before: {sent_before:#06x}", flush=True)
            assert hook_bytes[0:4] == bytes([0xDF, 0xF8, 0x04, 0xF0]), "Missing Thumb ldr.w pc,[pc,#4]"
            assert sent_before == 0xDF19, f"Unexpected initial sentinel: {sent_before:#x}"

            # 2. Boot -> Live View -> Official Main Menu -> Luminol Control Center
            vm.screendump("/tmp/s5_lmn_0_boot.png")
            vm.enter_live_view("/tmp/s5_lmn_0_liveview.png")
            vm.open_official_menu("/tmp/s5_lmn_1_mainmenu.png")
            cc_png = vm.enter_luminol_hub("/tmp/s5_lmn_3_highlight.png",
                                          "/tmp/s5_lmn_4_control_center.png")

            # Verify official FDL vector font rendered header text in Cyan
            from PIL import Image
            cc_im = Image.open(cc_png).convert("RGB")
            cyan_px = sum(
                1 for y in range(20, 56) for x in range(32, 460)
                if cc_im.getpixel((x, y))[2] > 180 and cc_im.getpixel((x, y))[1] > 130
            )
            print(f"  FDL header cyan text pixels (32..460, 20..56): {cyan_px}", flush=True)
            assert cyan_px > 400, f"FDL vector font header text missing (cyan_px={cyan_px})"

            # 3. Toggle Row 0 (Focus Beep Mute ON), then press BACK -> saves to SD
            #    (the Save & Exit row was removed: BACK/电源开关 are the only exits)
            vm.send_key("ret", hold_ms=300, wait_s=0.9)
            vm.screendump("/tmp/s5_lmn_5_toggled.png")
            vm.send_key("backspace", hold_ms=400, wait_s=3.0)
            vm.screendump("/tmp/s5_lmn_6_after_exit.png")

            # 4. Verify eep_ow LMCF + sentinel + live sound mute
            lm = support.decode_lmcf(read_bytes(svc, support.phys(syms["g_cfg"]), 64))
            sent_after = support.read_u16(svc, support.EEP_SENTINEL_PA)
            shadow_now = read_bytes(svc, support.EEP_PA, 64)
            beep0_sz = support.read_u32(svc, SOUND_TBL_PA + 0x14)
            beep0_addr = support.read_u32(svc, SOUND_TBL_PA + 0x04)
            print(
                f"  g_cfg (SD record source): magic={lm['magic']:#x} ver={lm['version']} "
                f"sz={lm['size']} crc={lm['crc']:#x} (calc={lm['calc']:#x}) "
                f"saves={lm['save_count']} mute={lm['focus_beep_mute']} "
                f"pmode={lm['persist_mode']} sentinel={sent_after:#06x} "
                f"beep0_addr={beep0_addr:#010x} beep0_sz={beep0_sz}",
                flush=True,
            )
            assert sent_after == 0xDF19, f"SENTINEL CORRUPTED: {sent_after:#x}"
            assert shadow_now == shadow_before, "eep_ow shadow must stay untouched (SD-only)"
            assert lm["magic"] == 0x46434D4C and lm["crc_ok"] and lm["save_count"] >= 1
            assert lm["focus_beep_mute"] == 1 and lm["menu_theme"] == 0
            # Muted entries must stay DMA-safe: size kept, addr -> silent PCM
            # (clearing size/addr wedged the real camera; see DEBUG_CARDS C12).
            assert beep0_addr == 0x0F1E0000, f"Expected beep0 addr=silence, got {beep0_addr:#x}"
            assert beep0_sz == 24064, f"Expected beep0 size kept (24064), got {beep0_sz}"

            print("\n=== ALL LUMINOL MENU + SD-ONLY PERSISTENCE CHECKS PASSED ===")
            return 0
        finally:
            vm.capture_state(syms, tag="menu")


if __name__ == "__main__":
    raise SystemExit(main())

#!/usr/bin/env python3
"""QEMU pvc03v verification for Luminol 512 B eep_ow commit-lite vs RAM ONLY.

Uses a fresh private /tmp flash with PVC03V_NAND_TRACE=1 to verify on live
Cortex-A7 (production cfg_save_to_eep() from output/luminol/LUMINOL.BIN):
  Case 1 (RAM ONLY, persist_mode=1):
    - cfg_save_to_eep(&g_cfg, 1) returns 0, 0 NAND PROGRAM / 0 ERASE.
    - RAM A & B shadows carry valid v1 LMCF, CRC32, save_count=1, 0xDF19.
  Case 2 (EEP LITE 512 B, persist_mode=0):
    - cfg_save_to_eep(&g_cfg, 1) returns 0.
    - EXACTLY 2 NAND ERASE / 128 NAND PROGRAM on ONLY L=109 (eep_ow_a) and
      L=110 (eep_ow_b); ZERO history / lens_hist / eep_act / postboot5 touch.
    - RAM A & B shadows carry save_count=2, persist_mode=0, valid CRC32, 0xDF19.
  Baseline guard:
    - output/qemu/flash_full.bin SHA-256 is byte-identical before and after.
"""
from __future__ import annotations

import os
import re
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import luminol_test_support as support  # noqa: E402
from s5svc_qemu import read_bytes, write_bytes  # noqa: E402

OUT_DIR = "/tmp/luminol_commit_lite_test"
PAGE_SZ = 2112


def _logical_blk(flash_raw: bytes, page: int) -> int:
    sp = flash_raw[page * PAGE_SZ + 512 : page * PAGE_SZ + 520]
    return int.from_bytes(sp[2:4], "big")


def main() -> int:
    base_sha_before = support.sha256_file(support.BASELINE_FLASH)
    print(f"Baseline flash SHA-256: {base_sha_before}", flush=True)

    syms = support.elf_symbols(support.MOD_ELF)
    fn_save = support.sym_value(syms, "cfg_save_to_eep")
    g_cfg_va = support.sym_value(syms, "g_cfg")
    assert fn_save is not None and g_cfg_va is not None, "Missing ELF symbols"
    g_cfg_pa = support.phys(g_cfg_va)
    print(f"ELF symbols: cfg_save_to_eep={fn_save:#x} g_cfg={g_cfg_va:#x}", flush=True)

    ports = support.PORT_MAP["commit-lite"]
    with support.QemuSession(
        OUT_DIR,
        gdb_port=ports["gdb"],
        qmp_sock=ports["qmp"],
        svc_sock=ports["svc"],
        extra_env={"PVC03V_NAND_TRACE": "1"},
    ) as vm:
        try:
            flash_raw = open(vm.flash_path, "rb").read()
            _, svc = vm.wait_ui_ready(timeout=65.0, settle_s=3.0)
            vm.load_luminol()

            # ---- Case 1: RAM ONLY (persist_mode=1) -> 0 NAND ops ----
            vm._errf.flush()
            pos0 = os.path.getsize(vm.err_path)
            cfg = bytearray(read_bytes(svc, g_cfg_pa, 64))
            cfg[0x10] = 1  # focus_beep_mute = ON
            cfg[0x13] = 1  # persist_mode = RAM ONLY
            write_bytes(svc, g_cfg_pa, bytes(cfg))

            rc1 = support.gdb_call(vm.gdb_port, fn_save, (g_cfg_va, 1), signed=True)
            vm._errf.flush()
            with open(vm.err_path, "rb") as f:
                f.seek(pos0)
                d1 = f.read().decode("utf-8", errors="replace")
            progs1 = [ln for ln in d1.splitlines() if "PROGRAM page=" in ln]
            erases1 = [ln for ln in d1.splitlines() if "ERASE block" in ln]
            lm1_a = support.decode_lmcf(read_bytes(svc, support.EEP_PA, 64))
            lm1_b = support.decode_lmcf(read_bytes(svc, support.EEP_B_PA, 64))
            s1_a = support.read_u16(svc, support.EEP_SENTINEL_PA)
            s1_b = support.read_u16(svc, support.EEP_B_SENTINEL_PA)
            print(f"[Case 1 RAM ONLY] rc={rc1} PROGRAM={len(progs1)} ERASE={len(erases1)} "
                  f"A_cnt={lm1_a['save_count']} B_cnt={lm1_b['save_count']} "
                  f"sent={s1_a:#x}/{s1_b:#x}", flush=True)
            assert rc1 == 0 and len(progs1) == 0 and len(erases1) == 0
            assert s1_a == 0xDF19 and s1_b == 0xDF19
            assert lm1_a["magic"] == 0x46434D4C and lm1_a["crc_ok"] and lm1_a["save_count"] == 1
            assert lm1_b["magic"] == 0x46434D4C and lm1_b["crc_ok"] and lm1_b["save_count"] == 1

            # ---- Case 2: EEP LITE 512 B (persist_mode=0) -> ONLY L=109, L=110 ----
            pos1 = os.path.getsize(vm.err_path)
            cfg = bytearray(read_bytes(svc, g_cfg_pa, 64))
            cfg[0x13] = 0  # persist_mode = EEP LITE (512 B)
            write_bytes(svc, g_cfg_pa, bytes(cfg))

            rc2 = support.gdb_call(vm.gdb_port, fn_save, (g_cfg_va, 1), timeout=45.0, signed=True)
            vm._errf.flush()
            with open(vm.err_path, "rb") as f:
                f.seek(pos1)
                d2 = f.read().decode("utf-8", errors="replace")
            progs2 = [ln for ln in d2.splitlines() if "PROGRAM page=" in ln]
            erases2 = [ln for ln in d2.splitlines() if "ERASE block" in ln]
            erased_pages = [int(re.search(r"page=(\d+)", ln).group(1)) for ln in erases2]
            erased_logical = [_logical_blk(flash_raw, pg) for pg in erased_pages]
            lm2_a = support.decode_lmcf(read_bytes(svc, support.EEP_PA, 64))
            lm2_b = support.decode_lmcf(read_bytes(svc, support.EEP_B_PA, 64))
            s2_a = support.read_u16(svc, support.EEP_SENTINEL_PA)
            s2_b = support.read_u16(svc, support.EEP_B_SENTINEL_PA)
            print(f"[Case 2 EEP LITE] rc={rc2} PROGRAM={len(progs2)} ERASE={len(erases2)} "
                  f"erased_pages={erased_pages} erased_logical={erased_logical}", flush=True)
            print(f"  RAM A: cnt={lm2_a['save_count']} pmode={lm2_a['persist_mode']} "
                  f"crc_ok={lm2_a['crc_ok']} sent={s2_a:#x}", flush=True)
            print(f"  RAM B: cnt={lm2_b['save_count']} pmode={lm2_b['persist_mode']} "
                  f"crc_ok={lm2_b['crc_ok']} sent={s2_b:#x}", flush=True)
            assert rc2 == 0
            assert len(erases2) == 2 and len(progs2) == 128
            assert erased_logical == [109, 110], f"Unexpected logical blocks: {erased_logical}"
            assert s2_a == 0xDF19 and s2_b == 0xDF19
            assert lm2_a["magic"] == 0x46434D4C and lm2_a["crc_ok"]
            assert lm2_a["focus_beep_mute"] == 1 and lm2_a["persist_mode"] == 0 and lm2_a["save_count"] == 2
            assert lm2_b["magic"] == 0x46434D4C and lm2_b["crc_ok"]
            assert lm2_b["focus_beep_mute"] == 1 and lm2_b["persist_mode"] == 0 and lm2_b["save_count"] == 2
        finally:
            vm.capture_state(syms, tag="commit-lite")

    assert support.sha256_file(support.BASELINE_FLASH) == base_sha_before
    print("\nCOMMIT_LITE_QEMU_TEST_PASS", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

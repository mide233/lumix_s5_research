#!/usr/bin/env python3
"""QEMU pvc03v verification for Luminol SD-only persistence (0 NAND writes).

Storage model since 2026-11-30: the 64 B v1 LMCF record lives ONLY in
a:/LUMINOL/LUMINOL.CFG (backslash path on the card).  Luminol never writes NAND
and never writes the official eep_ow RAM shadow (0x062BA000 / 0x062DA000),
because the official power-off path flushes that whole region to NAND.  Every
case here therefore asserts 0 NAND PROGRAM / 0 NAND ERASE and a byte-identical
shadow.

Cases (live Cortex-A7, PVC03V_NAND_TRACE=1, fresh private /tmp flash):
  1. No SD card: cfg_save_to_sd_store() -> 1 (RAM copy kept), 0 NAND, shadow intact.
  2. Live in-RAM VFS mock: -> 0, writes 64 B LMCF with disp=1 / mode=1, 0 NAND;
     cfg_load_best() precedence:
       (a) SD present -> SD wins even when the legacy shadow looks "newer"
       (b) corrupt SD -> legacy shadow read-only fallback (never rewritten)
       (c) neither valid -> built-in defaults
  3. Legacy RAM-ONLY flag: storage is still SD, still 0 NAND.
  4. Focus Beep Mute keeps the sound table DMA-safe (real-HW freeze x2).
  5. Re-entry suppression cap (real-HW lock-out regression).
"""
from __future__ import annotations

import hashlib
import os
import re
import struct
import subprocess
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import luminol_test_support as support  # noqa: E402
from s5svc_qemu import read_bytes, write_bytes  # noqa: E402

OUT_DIR = "/tmp/luminol_commit_lite_test"

VFS_MOCK_C = r"""
#include <stdint.h>

typedef struct {
    uint32_t open_calls;
    uint32_t close_calls;
    uint32_t read_calls;
    uint32_t write_calls;
    uint32_t last_disp;
    uint32_t last_mode;
    uint32_t file_present;
    uint32_t file_len;
    char     last_path[64];
    uint8_t  file_data[128];
} vfs_mock_t;

#define ST ((volatile vfs_mock_t *)(VFS_STATE_ADDR))

uint32_t mock_open(void *f, const char *path, int disp, int mode)
{
    (void)f;
    ST->open_calls++;
    ST->last_disp = (uint32_t)disp;
    ST->last_mode = (uint32_t)mode;
    for (int i = 0; i < 63; i++) {
        char ch = path[i];
        ST->last_path[i] = ch;
        if (!ch) break;
    }
    ST->last_path[63] = '\0';
    if (mode == 0) {
        return ST->file_present ? 0u : 1u;
    }
    ST->file_present = 1u;
    ST->file_len = 0u;
    return 0u;
}

uint32_t mock_close(void *f)
{
    (void)f;
    ST->close_calls++;
    return 0u;
}

uint32_t mock_read(void *f, void *buf, uint32_t len)
{
    (void)f;
    ST->read_calls++;
    if (!ST->file_present)
        return 0u;
    uint32_t n = (len < ST->file_len) ? len : ST->file_len;
    uint8_t *dst = (uint8_t *)buf;
    for (uint32_t i = 0; i < n; i++)
        dst[i] = ST->file_data[i];
    return n;
}

uint32_t mock_write(void *f, const void *buf, uint32_t len)
{
    (void)f;
    ST->write_calls++;
    uint32_t n = (len > 128u) ? 128u : len;
    const uint8_t *src = (const uint8_t *)buf;
    for (uint32_t i = 0; i < n; i++)
        ST->file_data[i] = src[i];
    ST->file_len = n;
    return n;
}
"""


def _build_vfs_mock(out_dir: str, code_va: int, state_va: int) -> tuple[bytes, dict[str, int]]:
    c_path = os.path.join(out_dir, "vfs_mock.c")
    ld_path = os.path.join(out_dir, "vfs_mock.ld")
    elf_path = os.path.join(out_dir, "vfs_mock.elf")
    bin_path = os.path.join(out_dir, "vfs_mock.bin")
    with open(c_path, "w", encoding="utf-8") as f:
        f.write(VFS_MOCK_C)
    with open(ld_path, "w", encoding="utf-8") as f:
        f.write(f"SECTIONS {{ . = {code_va:#x}; .text : {{ *(.text*) *(.rodata*) }} }}\n")
    subprocess.run(
        [
            "arm-none-eabi-gcc", "-mcpu=cortex-a7", "-mthumb", "-Os",
            f"-DVFS_STATE_ADDR={state_va:#x}u",
            "-ffreestanding", "-fno-builtin", "-fno-pic", "-fno-pie",
            "-nostdlib", "-nostartfiles", "-T", ld_path, "-o", elf_path, c_path,
        ],
        check=True,
    )
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", elf_path, bin_path], check=True)
    syms = support.elf_symbols(elf_path)
    return open(bin_path, "rb").read(), syms


def _pack_lmcf(save_count: int, *, mute: int = 0, pmode: int = 2, lut_en: int = 0) -> bytes:
    body = bytearray(48)
    body[0x00] = mute
    body[0x02] = 1  # boot_diag_badge
    body[0x03] = pmode
    body[0x10] = lut_en
    crc = zlib.crc32(bytes(body)) & 0xFFFFFFFF
    hdr = struct.pack("<IHHII", 0x46434D4C, 1, 64, save_count, crc)
    return hdr + bytes(body)


def _read_nand_ops(vm: support.QemuSession, pos: int) -> tuple[int, list[str], list[str]]:
    vm._errf.flush()
    with open(vm.err_path, "rb") as f:
        f.seek(pos)
        txt = f.read().decode("utf-8", errors="replace")
    new_pos = os.path.getsize(vm.err_path)
    progs = [ln for ln in txt.splitlines() if "PROGRAM page=" in ln]
    erases = [ln for ln in txt.splitlines() if "ERASE block" in ln]
    return new_pos, progs, erases


def main() -> int:
    os.makedirs(OUT_DIR, exist_ok=True)
    base_sha = hashlib.sha256(open(support.BASELINE_FLASH, "rb").read()).hexdigest()
    print(f"Baseline flash SHA-256: {base_sha}", flush=True)

    syms = support.elf_symbols(support.MOD_ELF)
    vfs_mock_va = (syms["__bss_end"] + 0xFF) & ~0xFF
    vfs_state_va = vfs_mock_va + 0x400
    assert vfs_state_va + 0x400 <= 0x06380000, (
        f"Not enough WIN0 margin above __bss_end={syms['__bss_end']:#x} for VFS mock"
    )
    vfs_mock_pa = support.phys(vfs_mock_va)
    vfs_state_pa = support.phys(vfs_state_va)
    fn_save = syms["cfg_save_to_sd_store"] | 1
    fn_load = syms["cfg_load_best"] | 1
    g_cfg_va = syms["g_cfg"]
    g_cfg_pa = support.phys(g_cfg_va)
    g_ctx_pa = support.phys(syms["g_ctx"])
    print(f"ELF symbols: cfg_save_to_sd_store={fn_save:#x} cfg_load_best={fn_load:#x} "
          f"g_cfg={g_cfg_va:#x} vfs_mock={vfs_mock_va:#x}", flush=True)

    mock_bin, mock_syms = _build_vfs_mock(OUT_DIR, vfs_mock_va, vfs_state_va)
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
            _, svc = vm.wait_ui_ready(timeout=support.BOOT_WAIT_S, settle_s=3.0)
            vm.load_luminol()

            ctx_va = struct.unpack("<I", read_bytes(svc, g_ctx_pa, 4))[0]
            ctx_pa = support.phys(ctx_va)

            # ---- Case 1: no SD card -> RAM copy kept, 0 NAND, shadow untouched ----
            vm._errf.flush()
            pos = os.path.getsize(vm.err_path)
            shadow_before = read_bytes(svc, support.EEP_PA, 64)
            cfg = bytearray(read_bytes(svc, g_cfg_pa, 64))
            cfg[0x10] = 1  # focus_beep_mute = ON
            write_bytes(svc, g_cfg_pa, bytes(cfg))

            rc1 = support.gdb_call(vm.gdb_port, fn_save, (g_cfg_va,), signed=True)
            pos, progs1, erases1 = _read_nand_ops(vm, pos)
            shadow_after = read_bytes(svc, support.EEP_PA, 64)
            s1 = support.read_u16(svc, support.EEP_SENTINEL_PA)
            g1 = support.decode_lmcf(read_bytes(svc, g_cfg_pa, 64))
            print(f"[Case 1 no-SD] rc={rc1} PROGRAM={len(progs1)} ERASE={len(erases1)} "
                  f"saves={g1['save_count']} sentinel={s1:#x} "
                  f"shadow_untouched={shadow_after == shadow_before}", flush=True)
            assert rc1 == 1, "no SD card must report 1 (RAM copy kept)"
            assert len(progs1) == 0 and len(erases1) == 0, "SD-only storage must never touch NAND"
            assert shadow_after == shadow_before, "eep_ow shadow must stay byte-identical"
            assert s1 == 0xDF19 and g1["crc_ok"] and g1["save_count"] == 1

            # ---- Case 2: live in-RAM VFS mock wired to ctx->file_* ----
            write_bytes(svc, vfs_mock_pa, mock_bin)
            write_bytes(svc, vfs_state_pa, b"\x00" * 256)
            orig_vfs = read_bytes(svc, ctx_pa + 0x1C, 16)
            write_bytes(
                svc, ctx_pa + 0x1C,
                struct.pack(
                    "<4I",
                    mock_syms["mock_open"] | 1,
                    mock_syms["mock_close"] | 1,
                    mock_syms["mock_read"] | 1,
                    mock_syms["mock_write"] | 1,
                ),
            )
            try:
                rc2 = support.gdb_call(vm.gdb_port, fn_save, (g_cfg_va,), signed=True)
                pos, progs2, erases2 = _read_nand_ops(vm, pos)
                st_raw = read_bytes(svc, vfs_state_pa, 224)
                oc, cc, rdc, wrc, ldisp, lmode, fpres, flen = struct.unpack_from("<8I", st_raw, 0)
                lpath = st_raw[32:96].split(b"\x00", 1)[0].decode("ascii", errors="replace")
                sd_lm = support.decode_lmcf(st_raw[96:160])
                print(f"[Case 2 SD mock] rc={rc2} PROGRAM={len(progs2)} ERASE={len(erases2)} "
                      f"path={lpath!r} disp={ldisp} mode={lmode} wr={wrc} cl={cc} "
                      f"sd_cnt={sd_lm['save_count']} sd_crc_ok={sd_lm['crc_ok']}", flush=True)
                assert rc2 == 0 and len(progs2) == 0 and len(erases2) == 0
                assert lpath == "a:\\LUMINOL\\LUMINOL.CFG" and ldisp == 1 and lmode == 1
                assert wrc == 1 and cc == 1 and flen == 64
                assert sd_lm["magic"] == 0x46434D4C and sd_lm["crc_ok"] and sd_lm["save_count"] == 2

                # 2a: SD present -> SD always wins, even if the legacy shadow is "newer".
                write_bytes(svc, vfs_state_pa + 96, _pack_lmcf(10, mute=0, pmode=2))
                write_bytes(svc, vfs_state_pa + 24, struct.pack("<II", 1, 64))
                write_bytes(svc, support.EEP_PA, _pack_lmcf(99, mute=1, pmode=2))
                src_a = support.gdb_call(vm.gdb_port, fn_load, (ctx_va, g_cfg_va), signed=True)
                g_a = support.decode_lmcf(read_bytes(svc, g_cfg_pa, 64))
                print(f"  [2a SD wins] src={src_a} cnt={g_a['save_count']} "
                      f"mute={g_a['focus_beep_mute']}", flush=True)
                assert src_a == 2 and g_a["save_count"] == 10 and g_a["focus_beep_mute"] == 0

                # 2b: corrupt SD -> legacy shadow read-only fallback, never rewritten.
                bad_sd = bytearray(_pack_lmcf(11, mute=0, pmode=2))
                bad_sd[0x10] ^= 0xFF
                write_bytes(svc, vfs_state_pa + 96, bytes(bad_sd))
                shadow_b = _pack_lmcf(12, mute=1, pmode=2, lut_en=1)
                write_bytes(svc, support.EEP_PA, shadow_b)
                src_b = support.gdb_call(vm.gdb_port, fn_load, (ctx_va, g_cfg_va), signed=True)
                g_b = support.decode_lmcf(read_bytes(svc, g_cfg_pa, 64))
                print(f"  [2b corrupt SD -> shadow] src={src_b} cnt={g_b['save_count']} "
                      f"lut={g_b['lut_enable']}", flush=True)
                assert src_b == 1 and g_b["save_count"] == 12 and g_b["lut_enable"] == 1
                assert read_bytes(svc, support.EEP_PA, 64) == shadow_b, "shadow must not be rewritten"

                # 2c: neither source valid -> built-in defaults.
                write_bytes(svc, vfs_state_pa + 96, b"\x00" * 64)
                write_bytes(svc, support.EEP_PA, b"\x00" * 64)
                src_c = support.gdb_call(vm.gdb_port, fn_load, (ctx_va, g_cfg_va), signed=True)
                g_c = support.decode_lmcf(read_bytes(svc, g_cfg_pa, 64))
                print(f"  [2c nothing valid] src={src_c} cnt={g_c['save_count']}", flush=True)
                assert src_c == 0 and g_c["save_count"] == 0 and g_c["magic"] == 0x46434D4C

                # Case 3: legacy RAM-ONLY flag -> storage is still SD, still 0 NAND.
                wrc_before = struct.unpack("<I", read_bytes(svc, vfs_state_pa + 12, 4))[0]
                cfg = bytearray(read_bytes(svc, g_cfg_pa, 64))
                cfg[0x13] = 1
                write_bytes(svc, g_cfg_pa, bytes(cfg))
                rc3 = support.gdb_call(vm.gdb_port, fn_save, (g_cfg_va,), signed=True)
                pos, progs3, erases3 = _read_nand_ops(vm, pos)
                wrc_after = struct.unpack("<I", read_bytes(svc, vfs_state_pa + 12, 4))[0]
                print(f"[Case 3 legacy RAM-ONLY flag] rc={rc3} "
                      f"sd_writes={wrc_after - wrc_before} "
                      f"PROGRAM={len(progs3)} ERASE={len(erases3)}", flush=True)
                assert rc3 == 0
                assert wrc_after == wrc_before + 1, "storage is SD-only, so the file is still written"
                assert len(progs3) == 0 and len(erases3) == 0
            finally:
                write_bytes(svc, ctx_pa + 0x1C, orig_vfs)

            # ---- Case 5 (numbering kept from the old suite): re-entry suppression ----
            fn_enter = syms["luminol_menu_enter"] | 1
            now = support.gdb_call(vm.gdb_port, syms["ui_now32"] | 1, ())
            write_bytes(svc, support.phys(syms["g_has_exited"]), b"\x01")
            write_bytes(svc, support.phys(syms["g_suppress_left"]), b"\x02")
            write_bytes(svc, support.phys(syms["g_exit_window"]), struct.pack("<I", 24000000))
            write_bytes(svc, support.phys(syms["g_suppressed_total"]), struct.pack("<I", 0))
            write_bytes(svc, support.phys(syms["g_last_exit_cnt"]), struct.pack("<I", now))
            entered_before = support.read_diag(svc)["reserved"][4]
            for _ in range(2):
                support.gdb_call(vm.gdb_port, fn_enter, (0, 0))
            d5 = support.read_diag(svc)
            left = read_bytes(svc, support.phys(syms["g_suppress_left"]), 1)[0]
            total = struct.unpack("<I", read_bytes(svc, support.phys(syms["g_suppressed_total"]), 4))[0]
            print(f"[Case 4 re-entry cap] suppressed={total} left={left} "
                  f"entries {entered_before}->{d5['reserved'][4]} diag7={d5['reserved'][7]:#010x}",
                  flush=True)
            assert total == 2 and left == 0, "must swallow exactly the armed count then stop"
            assert d5["reserved"][4] == entered_before, "suppressed calls must not enter the Hub"
            assert d5["reserved"][7] & 0xFFFF == 2

            # ---- Case 5: Focus Beep Mute keeps the table DMA-safe ----
            tbl_pa = 0x86E35100
            silence_va = 0x0F1E0000   # table entries hold VAs; SVC reads use the PA alias
            silence_pa = 0x8F1E0000
            raw0 = read_bytes(svc, tbl_pa, 32 * 4)
            fn_mute = syms["feat_sfx_apply_mute"] | 1
            support.gdb_call(vm.gdb_port, fn_mute, (1,))
            raw1 = read_bytes(svc, tbl_pa, 32 * 4)
            for i in range(4):
                e0 = struct.unpack_from("<8I", raw0, 32 * i)
                e1 = struct.unpack_from("<8I", raw1, 32 * i)
                if i < 2:
                    assert e1[1] == silence_va, f"slot {i} addr must point at silence: {e1[1]:#x}"
                    assert e1[5] == e0[5] and e1[5] != 0, f"slot {i} must keep its size: {e1[5]}"
                    assert e1[0] == e0[0] and e1[2:5] == e0[2:5] and e1[6:] == e0[6:]
                else:
                    assert e1 == e0, f"slot {i} must be untouched by mute"
            sil = read_bytes(svc, silence_pa, 4096)
            assert sil == b"\x00" * 4096, "silence buffer must be zero-filled PCM"
            support.gdb_call(vm.gdb_port, fn_mute, (0,))
            raw2 = read_bytes(svc, tbl_pa, 32 * 4)
            assert raw2 == raw0, "unmute must restore the sound table byte-for-byte"
            print("[Case 5 mute] slots 0/1 -> addr=silence,size kept ; unmute restored byte-for-byte",
                  flush=True)
        finally:
            vm.capture_state(syms, tag="commit-lite")

    assert hashlib.sha256(open(support.BASELINE_FLASH, "rb").read()).hexdigest() == base_sha
    print("COMMIT_LITE_QEMU_TEST_PASS", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

#!/usr/bin/env python3
"""QEMU pvc03v verification for Luminol graceful persistence (SD + AUTO, RAM ONLY, 512 B EEP LITE).

Verifies on live Cortex-A7 with PVC03V_NAND_TRACE=1 over a fresh private /tmp flash:
  1. SD + AUTO (persist_mode=2, SD absent in QEMU):
     - cfg_save_to_eep(g_cfg, 1) returns 1 (RAM saved, SD unavailable)
     - 0 NAND PROGRAM / 0 NAND ERASE, RAM A & B updated, 0xDF19 intact.
  2. SD + AUTO (persist_mode=2, live Cortex-A7 in-RAM VFS mock wired to ctx->file_*):
     - cfg_save_to_eep(g_cfg, 1) returns 0 (SD + RAM OK), 0 NAND PROGRAM / 0 NAND ERASE
     - ui_sd_open() passes exact disp=1 (CREATE_ALWAYS), mode=1 (WRITE) on "a:\\LUMINOL\\LUMINOL.CFG"
     - 64 B v1 LMCF + CRC32 written to virtual SD file & handle closed cleanly
     - cfg_load_best() precedence verified on Cortex-A7:
       (a) SD newer than eep_ow -> loads SD (rc=2) and mirrors to RAM shadow A+B
       (b) eep_ow newer than SD -> loads eep_ow (rc=1)
       (c) Corrupt SD CRC32 -> rejects SD and falls back cleanly to eep_ow (rc=1)
  3. RAM ONLY (persist_mode=1):
     - cfg_save_to_eep(g_cfg, 1) returns 0, 0 SD writes, 0 NAND PROGRAM / 0 NAND ERASE.
  4. Explicit EEP LITE (persist_mode=0, commit_nand=1):
     - cfg_save_to_eep(g_cfg, 1) returns 0
     - Exact 128 PROGRAM / 2 ERASE strictly on L=109 (eep_ow_a) and L=110 (eep_ow_b)
     - Zero touch to history (L=115..116) or lens_hist (L=117..119); 0xDF19 intact.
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


def _logical_blk(flash_raw: bytes, page: int) -> int:
    phys_blk = page // 64
    base = phys_blk * 64 * 2112
    if base + 516 > len(flash_raw):
        return -1
    return struct.unpack_from(">H", flash_raw, base + 514)[0]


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
    fn_save = syms["cfg_save_to_eep"] | 1
    fn_load = syms["cfg_load_best"] | 1
    g_cfg_va = syms["g_cfg"]
    g_cfg_pa = support.phys(g_cfg_va)
    g_ctx_pa = support.phys(syms["g_ctx"])
    print(f"ELF symbols: cfg_save_to_eep={fn_save:#x} cfg_load_best={fn_load:#x} "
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
            _, svc = vm.wait_ui_ready(timeout=65.0, settle_s=3.0)
            vm.load_luminol()

            ctx_va = struct.unpack("<I", read_bytes(svc, g_ctx_pa, 4))[0]
            ctx_pa = support.phys(ctx_va)

            # ---- Case 1: SD + AUTO (default persist_mode=2), SD absent in QEMU -> 0 NAND ops ----
            vm._errf.flush()
            pos = os.path.getsize(vm.err_path)
            cfg = bytearray(read_bytes(svc, g_cfg_pa, 64))
            assert cfg[0x13] == 2, f"Expected default persist_mode=2 (SD + AUTO), got {cfg[0x13]}"
            cfg[0x10] = 1  # focus_beep_mute = ON
            write_bytes(svc, g_cfg_pa, bytes(cfg))

            rc1 = support.gdb_call(vm.gdb_port, fn_save, (g_cfg_va, 1), signed=True)
            pos, progs1, erases1 = _read_nand_ops(vm, pos)
            lm1_a = support.decode_lmcf(read_bytes(svc, support.EEP_PA, 64))
            lm1_b = support.decode_lmcf(read_bytes(svc, support.EEP_B_PA, 64))
            s1_a = support.read_u16(svc, support.EEP_SENTINEL_PA)
            s1_b = support.read_u16(svc, support.EEP_B_SENTINEL_PA)
            print(f"[Case 1 SD+AUTO no-SD] rc={rc1} PROGRAM={len(progs1)} ERASE={len(erases1)} "
                  f"A_cnt={lm1_a['save_count']} B_cnt={lm1_b['save_count']} sent={s1_a:#x}/{s1_b:#x}", flush=True)
            assert rc1 == 1 and len(progs1) == 0 and len(erases1) == 0
            assert s1_a == 0xDF19 and s1_b == 0xDF19
            assert lm1_a["magic"] == 0x46434D4C and lm1_a["crc_ok"] and lm1_a["save_count"] == 1
            assert lm1_b["magic"] == 0x46434D4C and lm1_b["crc_ok"] and lm1_b["save_count"] == 1

            # ---- Case 2: SD + AUTO with live Cortex-A7 in-RAM VFS mock ----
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
                rc2 = support.gdb_call(vm.gdb_port, fn_save, (g_cfg_va, 1), signed=True)
                pos, progs2, erases2 = _read_nand_ops(vm, pos)
                st_raw = read_bytes(svc, vfs_state_pa, 224)
                oc, cc, rdc, wrc, ldisp, lmode, fpres, flen = struct.unpack_from("<8I", st_raw, 0)
                lpath = st_raw[32:96].split(b"\x00", 1)[0].decode("ascii", errors="replace")
                sd_lm = support.decode_lmcf(st_raw[96:160])
                print(f"[Case 2 SD+AUTO mock] rc={rc2} PROGRAM={len(progs2)} ERASE={len(erases2)} "
                      f"path={lpath!r} disp={ldisp} mode={lmode} wr={wrc} cl={cc} "
                      f"sd_cnt={sd_lm['save_count']} sd_crc_ok={sd_lm['crc_ok']}", flush=True)
                assert rc2 == 0 and len(progs2) == 0 and len(erases2) == 0
                assert lpath == "a:\\LUMINOL\\LUMINOL.CFG" and ldisp == 1 and lmode == 1
                assert wrc == 1 and cc == 1 and flen == 64
                assert sd_lm["magic"] == 0x46434D4C and sd_lm["crc_ok"] and sd_lm["save_count"] == 2

                # Case 2a: SD newer (save_count=10, mute=0) vs eep_ow (save_count=2, mute=1)
                write_bytes(svc, vfs_state_pa + 96, _pack_lmcf(10, mute=0, pmode=2))
                write_bytes(svc, vfs_state_pa + 24, struct.pack("<II", 1, 64))
                src_a = support.gdb_call(vm.gdb_port, fn_load, (ctx_va, g_cfg_va), signed=True)
                g_a = support.decode_lmcf(read_bytes(svc, g_cfg_pa, 64))
                ram_a = support.decode_lmcf(read_bytes(svc, support.EEP_PA, 64))
                print(f"  [2a SD newer] src={src_a} cfg_cnt={g_a['save_count']} mute={g_a['focus_beep_mute']} "
                      f"mirrored_ram_cnt={ram_a['save_count']}", flush=True)
                assert src_a == 2 and g_a["save_count"] == 10 and g_a["focus_beep_mute"] == 0
                assert ram_a["save_count"] == 10

                # Case 2b: eep_ow newer (save_count=12, lut_en=1) vs SD (save_count=10)
                write_bytes(svc, support.EEP_PA, _pack_lmcf(12, mute=1, pmode=2, lut_en=1))
                src_b = support.gdb_call(vm.gdb_port, fn_load, (ctx_va, g_cfg_va), signed=True)
                g_b = support.decode_lmcf(read_bytes(svc, g_cfg_pa, 64))
                print(f"  [2b EEP newer] src={src_b} cfg_cnt={g_b['save_count']} lut={g_b['lut_enable']}", flush=True)
                assert src_b == 1 and g_b["save_count"] == 12 and g_b["lut_enable"] == 1

                # Case 2c: Corrupt SD CRC -> reject SD, fall back cleanly to eep_ow (save_count=12)
                bad_sd = bytearray(_pack_lmcf(99, mute=0, pmode=2))
                bad_sd[0x10] ^= 0xFF
                write_bytes(svc, vfs_state_pa + 96, bytes(bad_sd))
                src_c = support.gdb_call(vm.gdb_port, fn_load, (ctx_va, g_cfg_va), signed=True)
                g_c = support.decode_lmcf(read_bytes(svc, g_cfg_pa, 64))
                print(f"  [2c Corrupt SD] src={src_c} cfg_cnt={g_c['save_count']}", flush=True)
                assert src_c == 1 and g_c["save_count"] == 12

                # Case 3: RAM ONLY (persist_mode=1) -> 0 SD writes, 0 NAND ops
                wrc_before = struct.unpack("<I", read_bytes(svc, vfs_state_pa + 12, 4))[0]
                cfg = bytearray(read_bytes(svc, g_cfg_pa, 64))
                cfg[0x13] = 1  # RAM ONLY
                write_bytes(svc, g_cfg_pa, bytes(cfg))
                rc3 = support.gdb_call(vm.gdb_port, fn_save, (g_cfg_va, 1), signed=True)
                pos, progs3, erases3 = _read_nand_ops(vm, pos)
                wrc_after = struct.unpack("<I", read_bytes(svc, vfs_state_pa + 12, 4))[0]
                print(f"[Case 3 RAM ONLY] rc={rc3} sd_writes={wrc_after - wrc_before} "
                      f"PROGRAM={len(progs3)} ERASE={len(erases3)}", flush=True)
                assert rc3 == 0 and wrc_after == wrc_before and len(progs3) == 0 and len(erases3) == 0
            finally:
                write_bytes(svc, ctx_pa + 0x1C, orig_vfs)

            # ---- Case 5: re-entry suppression is fail-safe (real-HW lock-out regression) ----
            # After Save & Exit the Hub swallows stale SET events, but at most
            # LUMINOL_REENTRY_SUPPRESS_MAX calls per exit (test arms 2); a frozen/slow timer must
            # never lock the entry out until battery pull.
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
            print(f"[Case 5 re-entry cap] suppressed={total} left={left} "
                  f"entries {entered_before}->{d5['reserved'][4]} diag7={d5['reserved'][7]:#010x}", flush=True)
            assert total == 2 and left == 0, "must swallow exactly 2 stale entries then stop suppressing"
            assert d5["reserved"][4] == entered_before, "suppressed calls must not enter the Hub"
            assert d5["reserved"][7] & 0xFFFF == 2

            # ---- Case 6: Focus Beep Mute keeps the table DMA-safe (real-HW freeze x2) ----
            # Hardware lesson: clearing size and/or addr wedges the audio task
            # (zero-length DMA, or DMA from physical 0).  A muted entry must stay
            # fully valid: same size, addr pointing at zero-filled PCM.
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
            print("[Case 6 mute] slots 0/1 -> addr=silence,size kept ; unmute restored byte-for-byte",
                  flush=True)

            # ---- Case 4: Explicit EEP LITE 512 B (persist_mode=0) -> ONLY L=109, L=110 ----
            cfg = bytearray(read_bytes(svc, g_cfg_pa, 64))
            cfg[0x13] = 0  # EEP LITE (512 B)
            write_bytes(svc, g_cfg_pa, bytes(cfg))

            rc4 = support.gdb_call(vm.gdb_port, fn_save, (g_cfg_va, 1), timeout=45.0, signed=True)
            pos, progs4, erases4 = _read_nand_ops(vm, pos)
            erased_pages = [int(re.search(r"page=(\d+)", ln).group(1)) for ln in erases4]
            erased_logical = [_logical_blk(flash_raw, pg) for pg in erased_pages]
            lm4_a = support.decode_lmcf(read_bytes(svc, support.EEP_PA, 64))
            lm4_b = support.decode_lmcf(read_bytes(svc, support.EEP_B_PA, 64))
            s4_a = support.read_u16(svc, support.EEP_SENTINEL_PA)
            s4_b = support.read_u16(svc, support.EEP_B_SENTINEL_PA)
            print(f"[Case 4 EEP LITE] rc={rc4} PROGRAM={len(progs4)} ERASE={len(erases4)} "
                  f"erased_pages={erased_pages} erased_logical={erased_logical}", flush=True)
            assert rc4 == 0
            assert len(erases4) == 2 and len(progs4) == 128
            assert erased_logical == [109, 110], f"Unexpected logical blocks: {erased_logical}"
            assert s4_a == 0xDF19 and s4_b == 0xDF19
            assert lm4_a["magic"] == 0x46434D4C and lm4_a["crc_ok"] and lm4_a["persist_mode"] == 0
            assert lm4_b["magic"] == 0x46434D4C and lm4_b["crc_ok"] and lm4_b["persist_mode"] == 0
        finally:
            vm.capture_state(syms, tag="commit-lite")

    assert hashlib.sha256(open(support.BASELINE_FLASH, "rb").read()).hexdigest() == base_sha
    print("COMMIT_LITE_QEMU_TEST_PASS", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

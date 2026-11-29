#!/usr/bin/env python3
"""Phase 2 QEMU pvc03v acceptance suite for Luminol (LUMIX DC-S5 Modloader).

Runs three gates against output/luminol/program_v20_luminol.bin:
  Gate A: Normal UI boot regression (0 pixel diffs >10 outside battery icon,
          rc=0, body_ver=0x0200, red-zone 0x06280004..0x063C8C50 untouched).
  Gate B: Factory OSD self-test regression (Plane A byte-identical to baseline).
  Gate C: Real Cortex-A7 instruction-level execution of all 7 Luminol stub
          validation/exec branches at 0x06351005 (luminol_run_mem):
            1. Valid LUMINOL.BIN (mod_hello): LMOK, mod_rc=0x20261127, HLO1, BSS=0
            2. Corrupted CRC32: ERR_CRC + destination memory wiped to 0
            3. Bad magic: ERR_HDR
            4. Body version mismatch: ERR_VER
            5. Out-of-bounds load_addr (red zone): ERR_ADDR
            6. Truncated payload: ERR_READ
            7. Q.MENU safe-skip key held: LSKP (module skipped)
"""
from __future__ import annotations

import json
import os
import socket
import struct
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import luminol_test_support as support  # noqa: E402
from luminol_test_support import (  # noqa: E402
    qmp_connect,
    read_diag,
    gdb_invoke_run_mem,
)
from mk_luminol import pack_luminol  # noqa: E402
from s5_qemu_run import BASE_ENV, QEMU  # noqa: E402
from s5svc_qemu import Service, read_bytes, write_bytes  # noqa: E402

PROG_STOCK = support.PROGRAM_STOCK
PROG_LUM = support.PROGRAM_LUM
EXPECT_BODY_VER = support.EXPECT_BODY_VER
MOD_HELLO_BIN = support.MOD_HELLO_BIN
LUMINOL_BIN = support.LUMINOL_BIN

DIAG_BASE = support.DIAG_PA
TEST_IMG_BUF = 0x8F100000
TEST_IMG_VA = 0x0F100000
STUB_RUN_MEM = support.STUB_RUN_MEM
WIN0_BASE = support.WIN0[0]


def check_red_zone_untouched():
    stock = open(PROG_STOCK, "rb").read()
    lum = open(PROG_LUM, "rb").read()
    assert len(stock) == len(lum)
    # Tier 3 red zone: 0x06280004..0x063C8C50 (except intentional version/stub)
    # Specifically verify boot vectors, early init 0x063C8A00..0x063C8C50, and Channel 4 0x063CA7A6..0x063CAA00
    base = 0x06280000
    for name, a, b in [
        ("vectors 0x06280000..0x06280380", 0x06280000, 0x06280380),
        ("early_boot 0x063C8A00..0x063C8D00", 0x063C8A00, 0x063C8D00),
        ("channel4 0x063CA7A6..0x063CAA00", 0x063CA7A6, 0x063CAA00),
        ("vfs_mount 0x065D3FBA..0x065D4100", 0x065D3FBA, 0x065D4100),
    ]:
        assert stock[a - base : b - base] == lum[a - base : b - base], f"RED ZONE MODIFIED: {name}"
    print("PASS red_zone_untouched (vectors, early_boot, Channel 4, vfs_mount 100% byte-identical)")


def gate_a_ui_regression():
    print("\n--- Gate A: Normal UI boot regression (program_v20_luminol.bin) ---")
    p = subprocess.run(
        [
            sys.executable,
            os.path.join(ROOT, "tools/s5_qemu_run.py"),
            "--tag",
            "lum_ui",
            "--seconds",
            "45",
            "--program",
            PROG_LUM,
            "--env",
            "PVC03V_DMP_TRACE=1",
        ],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=True,
    )
    print(p.stdout.strip())
    from PIL import Image

    a = Image.open(os.path.join(ROOT, "output/qemu/ui_normal_boot.png")).convert("RGB")
    b = Image.open("/tmp/s5_lum_ui.png").convert("RGB")
    assert a.size == b.size, (a.size, b.size)
    pa, pb = a.load(), b.load()
    diffs = [
        (x, y)
        for y in range(a.size[1])
        for x in range(a.size[0])
        if max(abs(pa[x, y][i] - pb[x, y][i]) for i in range(3)) > 10
    ]
    # Exclude the two known post-baseline DMP fidelity improvements vs the
    # pre-battery / pre-V-flip ui_normal_boot.png baseline:
    #   1) top-right 5-bar battery icon (x > 800, y < 80)
    #   2) bottom-right "设置" offscreen-textured button flipped right-side-up by fa9b5a9 (x >= 820, y >= 560)
    outside_known = [
        (x, y) for (x, y) in diffs
        if not (x > 800 and y < 80) and not (x >= 820 and y >= 560)
    ]
    # Also verify the "设置" button itself still renders crisp white text pixels
    btn_white = sum(
        1 for y in range(565, 636) for x in range(825, 946)
        if min(pb[x, y]) > 180
    )
    print(
        f"PASS Gate A UI regression: size={a.size} outside_known_diffs={len(outside_known)} "
        f"btn_white_px={btn_white}"
    )
    assert len(outside_known) == 0, f"unexpected UI diffs: {outside_known[:10]}"
    assert btn_white > 400, f"expected crisp white '设置' button text, got {btn_white} px"


def gate_b_osd_regression():
    print("\n--- Gate B: Factory OSD self-test regression (program_v20_luminol.bin) ---")
    p = subprocess.run(
        [
            sys.executable,
            os.path.join(ROOT, "tools/s5_qemu_run.py"),
            "--tag",
            "lum_osd",
            "--seconds",
            "45",
            "--program",
            PROG_LUM,
            "--env",
            "PVC03V_OSD_SELFTEST=1",
            "--pmem",
            "0x8DC00000:0x2D0000:lum_planeA.bin",
        ],
        cwd=ROOT,
        capture_output=True,
        text=True,
        check=True,
    )
    print(p.stdout.strip())
    ref = open(os.path.join(ROOT, "output/qemu/osd_final_planeA.bin"), "rb").read(2949120)
    got = open("/tmp/lum_osd_lum_planeA.bin", "rb").read(2949120)
    assert ref == got, "OSD Plane A mismatch!"
    print("PASS Gate B OSD regression: 2,949,120 B byte-identical")


def gate_c_cortex_a7_stub_cases():
    print("\n--- Gate C: Cortex-A7 instruction-level tests of all 7 Luminol stub paths ---")
    ports = support.PORT_MAP["phase2"]
    sock = ports["svc"]
    qmp_path = ports["qmp"]
    uart = "/tmp/s5_lum_c.uart"
    err = "/tmp/s5_lum_c.err"
    gdb_port = ports["gdb"]
    for f in (sock, qmp_path, uart, err):
        if os.path.exists(f):
            os.unlink(f)

    env = dict(BASE_ENV)
    env["PVC03V_SVC"] = "1"
    cmd = [
        QEMU,
        "-M",
        "pvc03v",
        "-smp",
        "4",
        "-kernel",
        os.path.join(ROOT, "output/decrypted/loader1.bin"),
        "-device",
        f"loader,file={PROG_LUM},addr=0x86280000",
        "-chardev",
        f"socket,id=pvc03v-svc,path={sock},server=on,wait=off",
        "-display",
        "none",
        "-serial",
        "file:" + uart,
        "-monitor",
        "none",
        "-qmp",
        f"unix:{qmp_path},server,nowait",
        "-gdb",
        f"tcp:127.0.0.1:{gdb_port}",
    ]
    proc = subprocess.Popen(cmd, env=env, stderr=open(err, "wb"), stdout=subprocess.DEVNULL, cwd="/tmp")
    try:
        # Wait for boot (body_ver == 0x0281)
        deadline = time.time() + 30.0
        ver = 0
        while time.time() < deadline:
            if proc.poll() is not None:
                raise RuntimeError(f"QEMU exited early rc={proc.returncode}")
            if os.path.exists(sock):
                try:
                    with Service(path=sock, connect_timeout=1.0) as svc:
                        ver = struct.unpack("<H", read_bytes(svc, 0x863B0000, 2))[0]
                    if ver == EXPECT_BODY_VER:
                        break
                except Exception:
                    pass
            time.sleep(0.4)
        assert ver == EXPECT_BODY_VER, f"expected body_ver {EXPECT_BODY_VER:#x}, got {ver:#x}"
        # Give RTOS a moment to finish early zeroing of 0x06370000
        time.sleep(3.0)

        qmp_sock, qmp_cmd = qmp_connect(qmp_path)
        mod_raw = open(MOD_HELLO_BIN, "rb").read()
        mod_hello_elf = os.path.join(ROOT, "output/luminol/mod_hello.elf")
        from luminol_test_support import elf_symbols, sym_value
        hello_syms = elf_symbols(mod_hello_elf)
        hello_load_va = sym_value(hello_syms, "luminol_main") & ~1
        hello_bss_sz = sym_value(hello_syms, "__bss_end") - sym_value(hello_syms, "__bss_start")
        hello_load_pa = (hello_load_va & 0x7FFFFFFF) | 0x80000000
        valid_img = pack_luminol(
            mod_raw, hello_load_va, 1, hello_bss_sz, 0x0200, 0x0290, "luminol_hello"
        )

        svc = Service(path=sock, connect_timeout=5.0)
        try:
            def run_case(label: str, blob: bytes, expect_st: int, reported_len: int | None = None):
                write_bytes(svc, TEST_IMG_BUF, blob)
                # Pre-fill BSS area with 0xAA to prove Luminol zeroes BSS!
                write_bytes(svc, hello_load_pa + len(mod_raw), b"\xAA" * hello_bss_sz)
                ret = gdb_invoke_run_mem(gdb_port, TEST_IMG_VA, reported_len or len(blob), 0xFF)
                d = read_diag(svc)
                ok = ret == expect_st and d["status"] == expect_st
                print(
                    f"  {'PASS' if ok else 'FAIL'} {label:24s}: ret={ret:#010x} "
                    f"status={d['status']:#010x} detail={d['detail']:#010x} "
                    f"mod_rc={d['mod_rc']:#010x} name={d['mod_name']!r}"
                )
                assert ok, f"Case {label} failed: expected {expect_st:#x}, got ret={ret:#x}, diag={d}"
                return d

            # 1. Valid LUMINOL.BIN (mod_hello packed at its ELF load_addr)
            d1 = run_case("1_valid_mod_hello", valid_img, 0x4C4D4F4B)
            assert d1["mod_rc"] == 0x20261127
            assert d1["mod_name"] == "luminol_hello"
            assert d1["reserved"][0] == 0x314F4C48  # "HLO1"
            assert d1["reserved"][1] == (0x00010000 | EXPECT_BODY_VER)  # api_ver=1, body_ver
            assert d1["reserved"][2] == 0x00FF0001  # drive=0xFF, bss_ok=1
            assert d1["reserved"][3] == 0xCAFEBABE

            # 2. Corrupted CRC32 (flip 1 bit in payload) -> ERR_CRC + dst wiped!
            bad_crc = bytearray(valid_img)
            bad_crc[-1] ^= 0x01
            run_case("2_corrupt_crc32", bytes(bad_crc), 0x4C450005)
            wiped = read_bytes(svc, hello_load_pa, len(mod_raw))
            assert wiped == b"\x00" * len(mod_raw), "destination RAM was not wiped on CRC failure!"
            print("    -> verified destination RAM wiped to 0x00 on CRC error")

            # 3. Bad magic -> ERR_HDR
            bad_magic = bytearray(valid_img)
            bad_magic[0:4] = b"NOPE"
            run_case("3_bad_magic", bytes(bad_magic), 0x4C450001)

            # 4. Version mismatch (require 0x0290..0x0290 on 0x0281 body) -> ERR_VER
            bad_ver = pack_luminol(mod_raw, WIN0_BASE, 1, 16, 0x0290, 0x0290, "ver_mismatch")
            run_case("4_version_mismatch", bad_ver, 0x4C450002)

            # 5. Out-of-bounds load_addr (red zone 0x06280000) -> ERR_ADDR
            bad_addr = bytearray(valid_img)
            struct.pack_into("<I", bad_addr, 0x0C, 0x06280000)
            run_case("5_oob_load_addr", bytes(bad_addr), 0x4C450003)

            # 6. Truncated payload -> ERR_READ
            run_case("6_truncated_payload", valid_img, 0x4C450004, reported_len=len(valid_img) - 10)

            # 7. Safe-Skip Key (Q.MENU = QMP 'esc' held down) -> LSKP
            qmp_cmd(
                {
                    "execute": "input-send-event",
                    "arguments": {
                        "events": [{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": "esc"}}}]
                    },
                }
            )
            time.sleep(0.1)
            d7 = run_case("7_qmenu_safe_skip", valid_img, 0x4C534B50)
            assert d7["reserved"][0] == 0, "module executed despite Q.MENU safe-skip!"
            qmp_cmd(
                {
                    "execute": "input-send-event",
                    "arguments": {
                        "events": [{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": "esc"}}}]
                    },
                }
            )

        finally:
            try:
                from luminol_test_support import capture_guest_state, elf_symbols
                capture_guest_state(
                    locals().get("svc"),
                    "/tmp/s5_lum_c/guest",
                    elf_symbols(os.path.join(
                        ROOT, "output/luminol/mod_luminol_menu.elf")),
                    tag="phase2",
                )
            except Exception:
                pass
            try:
                svc.close()
            except Exception:
                pass

        qmp_cmd({"execute": "quit"})
        qmp_sock.close()
        proc.wait(timeout=10)
        assert proc.returncode == 0
        print("PASS Gate C: ALL 7 Cortex-A7 Luminol stub test cases PASSED!")
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except Exception:
                proc.kill()
        for f in (sock, qmp_path, uart, err):
            if os.path.exists(f):
                os.unlink(f)


def main():
    check_red_zone_untouched()
    gate_c_cortex_a7_stub_cases()
    gate_a_ui_regression()
    gate_b_osd_regression()
    for f in ("/tmp/s5_lum_ui.png", "/tmp/s5_lum_ui.uart", "/tmp/s5_lum_ui.err",
              "/tmp/s5_lum_osd.png", "/tmp/s5_lum_osd.uart", "/tmp/s5_lum_osd.err",
              "/tmp/lum_osd_lum_planeA.bin"):
        if os.path.exists(f):
            os.unlink(f)
    print("\n=== ALL LUMINOL PHASE 2 QEMU GATES PASSED ===")


if __name__ == "__main__":
    main()

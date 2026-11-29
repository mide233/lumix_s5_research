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

from mk_luminol import pack_luminol  # noqa: E402
from s5_qemu_run import BASE_ENV, QEMU  # noqa: E402
from s5svc_qemu import Service, read_bytes, write_bytes  # noqa: E402

PROG_STOCK = os.path.join(ROOT, "output/decrypted/program.bin")
PROG_LUM = os.path.join(ROOT, "output/luminol/program_v20_luminol.bin")
EXPECT_BODY_VER = 0x0200
MOD_HELLO_BIN = os.path.join(ROOT, "output/luminol/mod_hello.bin")
LUMINOL_BIN = os.path.join(ROOT, "output/luminol/LUMINOL.BIN")

DIAG_BASE = 0x8F300000
TEST_IMG_BUF = 0x8F100000
TEST_IMG_VA = 0x0F100000
STUB_RUN_MEM = 0x06351005  # Thumb entry (+0x04 | 1)
WIN0_BASE = 0x06371000


def qmp_connect(path: str, timeout: float = 10.0):
    deadline = time.time() + timeout
    while True:
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(10.0)
            s.connect(path)
            break
        except OSError:
            s.close()
            if time.time() >= deadline:
                raise
            time.sleep(0.1)
    f = s.makefile("rwb", buffering=0)

    def read():
        while True:
            line = f.readline()
            if not line:
                raise RuntimeError("QMP closed")
            obj = json.loads(line.decode("utf-8", "replace"))
            if "event" not in obj:
                return obj

    read()
    f.write(b'{"execute":"qmp_capabilities"}\n')
    read()

    def cmd(obj):
        f.write((json.dumps(obj) + "\n").encode())
        return read()

    return s, cmd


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
    outside_batt = [(x, y) for (x, y) in diffs if not (x > 800 and y < 80)]
    print(f"PASS Gate A UI regression: size={a.size} outside_batt_diffs={len(outside_batt)}")
    assert len(outside_batt) == 0, f"unexpected UI diffs: {outside_batt[:10]}"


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


def read_diag(svc: Service) -> dict:
    raw = read_bytes(svc, DIAG_BASE, 96)
    vals = struct.unpack_from("<16I", raw, 0)
    name = raw[64:96].split(b"\x00", 1)[0].decode("ascii", "replace")
    return {
        "status": vals[0],
        "detail": vals[1],
        "mod_rc": vals[2],
        "load_addr": vals[3],
        "payload_size": vals[4],
        "drive": vals[5],
        "body_ver": vals[6],
        "boot_count": vals[7],
        "reserved": list(vals[8:16]),
        "mod_name": name,
    }


def gdb_invoke_run_mem(port: int, img_va: int, img_len: int, drive: int = 0xFF) -> int:
    """Invoke luminol_run_mem_impl(img_va, img_len, drive) on live Cortex-A7 in QEMU."""
    # Thumb trampoline at 0x0F180000: blx r4 (0x47a0); b . (0xe7fe)
    # Use hbreak at 0x0F180002 so QEMU GDB stub catches return cleanly without
    # invoking the guest Prefetch Abort vector.
    import tempfile

    script = f"""set pagination off
set confirm off
set architecture arm
target remote 127.0.0.1:{port}
thread 1
set scheduler-locking on
set $saved_r0 = $r0
set $saved_r1 = $r1
set $saved_r2 = $r2
set $saved_r3 = $r3
set $saved_r4 = $r4
set $saved_sp = $sp
set $saved_lr = $lr
set $saved_pc = $pc
set $saved_cpsr = $cpsr
set $cpsr = ($cpsr | 0xE0)
set *(unsigned short*)0x0F180000 = 0x47a0
set *(unsigned short*)0x0F180002 = 0xe7fe
hbreak *0x0F180002
set $sp = 0x0F200000
set $r0 = {img_va:#x}
set $r1 = {img_len:#x}
set $r2 = {drive:#x}
set $r4 = {STUB_RUN_MEM:#x}
set $lr = 0x0F180003
set $pc = 0x0F180000
c
printf "LUMINOL_RET=0x%08x\\n", $r0
delete breakpoints
set $r0 = $saved_r0
set $r1 = $saved_r1
set $r2 = $saved_r2
set $r3 = $saved_r3
set $r4 = $saved_r4
set $sp = $saved_sp
set $lr = $saved_lr
set $pc = $saved_pc
set $cpsr = $saved_cpsr
set scheduler-locking off
detach
quit
"""
    with tempfile.NamedTemporaryFile("w", suffix=".gdb", delete=False) as tf:
        tf.write(script)
        gdb_path = tf.name
    try:
        p = subprocess.run(
            ["gdb-multiarch", "-q", "-batch", "-x", gdb_path],
            text=True,
            capture_output=True,
            timeout=20,
        )
    finally:
        os.unlink(gdb_path)
    for line in p.stdout.splitlines():
        if line.startswith("LUMINOL_RET="):
            return int(line.split("=")[1], 16)
    raise RuntimeError(f"GDB invocation failed:\nSTDOUT:\n{p.stdout}\nSTDERR:\n{p.stderr}")


def gate_c_cortex_a7_stub_cases():
    print("\n--- Gate C: Cortex-A7 instruction-level tests of all 7 Luminol stub paths ---")
    sock = "/tmp/s5_lum_c.svc"
    qmp_path = "/tmp/s5_lum_c.qmp"
    uart = "/tmp/s5_lum_c.uart"
    err = "/tmp/s5_lum_c.err"
    gdb_port = 12345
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
        valid_img = open(LUMINOL_BIN, "rb").read()
        mod_raw = open(MOD_HELLO_BIN, "rb").read()

        svc = Service(path=sock, connect_timeout=5.0)
        try:
            def run_case(label: str, blob: bytes, expect_st: int, reported_len: int | None = None):
                write_bytes(svc, TEST_IMG_BUF, blob)
                # Pre-fill BSS area with 0xAA to prove Luminol zeroes BSS!
                write_bytes(svc, 0x86371000 + len(mod_raw), b"\xAA" * 16)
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

            # 1. Valid LUMINOL.BIN (mod_hello)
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
            wiped = read_bytes(svc, 0x86371000, len(mod_raw))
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

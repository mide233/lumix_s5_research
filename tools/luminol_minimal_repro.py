#!/usr/bin/env python3
"""Minimal, hypothesis-specific Luminol repro probes (default iteration entry).

These are deliberately *not* canonical acceptance tests.  They answer one
question per run, as fast as the QEMU boot allows, and always leave a guest
snapshot behind for the failure-bundle runner.

  p6 (default): load the module, verify the LUT hook install/restore, bake one
                324x8 NV16 frame with the built-in CINEWARM preset, and check
                telemetry + sentinel.  No .cube staging, no UI navigation.
  p5:           load the module, open the Control Center, move to "Save &
                Exit", capture the official-menu frame and print its mean /
                unique colours / key pixels.  This isolates the p5_8d class
                of compositor problems without running the other 3 features.

Canonical suites remain tools/luminol_phase6_lut_qemu_test.py,
tools/luminol_phase5_qemu_test.py, tools/luminol_menu_qemu_test.py and
tools/luminol_qemu_test.py.  A minimal pass MUST NOT be reported as a
canonical pass.
"""
from __future__ import annotations

import argparse
import os
import shutil
import socket
import struct
import subprocess
import sys
import time
import traceback

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, "tools")
sys.path.insert(0, TOOLS)

from luminol_qemu_test import qmp_connect, read_diag  # noqa: E402
from s5_qemu_run import BASE_ENV, QEMU  # noqa: E402
from s5svc_qemu import Service, read_bytes, write_bytes  # noqa: E402
import luminol_test_support as support  # noqa: E402

BODY_VER_PA = 0x863B0000
EXPECT_BODY_VER = 0x0200


def _timestamp():
    return time.strftime("%Y%m%d-%H%M%S")


def _port_free(port: int) -> bool:
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind(("127.0.0.1", port))
        return True
    except OSError:
        return False
    finally:
        s.close()


def _wait_ready(svc_sock: str, proc, timeout: float = 90.0) -> None:
    """Phase-2-style readiness poll; avoids an unconditional 22 s sleep."""
    deadline = time.time() + timeout
    last = None
    while time.time() < deadline:
        if proc.poll() is not None:
            raise RuntimeError(f"QEMU exited early rc={proc.returncode}")
        if os.path.exists(svc_sock):
            try:
                with Service(path=svc_sock, connect_timeout=1.0) as svc:
                    ver = struct.unpack("<H", read_bytes(svc, BODY_VER_PA, 2))[0]
                if ver == EXPECT_BODY_VER:
                    # Official RTOS still clears 0x06370000 briefly after boot.
                    time.sleep(3.0)
                    return
                last = ver
            except Exception as exc:
                last = repr(exc)
        time.sleep(0.4)
    raise RuntimeError(f"boot readiness timeout (last={last!r})")


def _launch(out_dir: str, gdb_port: int, svc_sock: str, qmp_sock: str):
    os.makedirs(out_dir, exist_ok=True)
    flash = os.path.join(out_dir, "flash_full.bin")
    if not flash.startswith("/tmp/"):
        raise RuntimeError(f"private flash must be under /tmp: {flash}")
    # Unconditional fresh copy: no inherited eep state, never the baseline.
    shutil.copyfile(os.path.join(ROOT, "output/qemu/flash_full.bin"), flash)
    env = dict(BASE_ENV)
    # luminol-doctor: tmp-flash-guarded (assert above)
    env["PVC03V_FLASH"] = flash
    env["PVC03V_SVC"] = "1"
    env["PVC03V_KEY_TRACE"] = "1"
    cmd = [
        QEMU, "-M", "pvc03v", "-smp", "4",
        "-kernel", os.path.join(ROOT, "output/decrypted/loader1.bin"),
        "-device", f"loader,file={os.path.join(ROOT, 'output/luminol/program_v20_luminol.bin')},addr=0x86280000",
        "-chardev", f"socket,id=pvc03v-svc,path={svc_sock},server=on,wait=off",
        "-display", "none",
        "-serial", f"file:{os.path.join(out_dir, 'uart.log')}",
        "-monitor", "none",
        "-qmp", f"unix:{qmp_sock},server,nowait",
        "-gdb", f"tcp:127.0.0.1:{gdb_port}",
    ]
    print("$", " ".join(cmd), flush=True)
    err = open(os.path.join(out_dir, "qemu.err"), "wb")
    proc = subprocess.Popen(cmd, env=env, cwd=out_dir,
                            stdout=subprocess.DEVNULL, stderr=err)
    return proc, flash


def _stop(proc, qmp_s=None, svc=None):
    try:
        if svc is not None:
            svc.close()
    except Exception:
        pass
    try:
        if qmp_s is not None:
            qmp_s.close()
    except Exception:
        pass
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()


def _load_module(svc, gdb_port: int, img_path: str, test_img_buf: int,
                 test_img_va: int):
    img = open(img_path, "rb").read()
    write_bytes(svc, test_img_buf, img)
    from luminol_qemu_test import gdb_invoke_run_mem
    rc = gdb_invoke_run_mem(gdb_port, test_img_va, len(img), 0xFF)
    diag = read_diag(svc)
    print(f"load rc={rc:#x} status={diag['status']:#x} "
          f"mod={diag['mod_name']!r} load={diag['load_addr']:#x}", flush=True)
    if rc != 0x4C4D4F4B or diag["status"] != 0x4C4D4F4B:
        raise RuntimeError(f"LUMINOL.BIN load failed: {diag}")
    return diag


def _p6(out_dir: str) -> int:
    import luminol_phase6_lut_qemu_test as p6
    p6.OUT_DIR = out_dir
    p6.GDB_PORT = 12397
    p6.QMP_SOCK = os.path.join(out_dir, "qmp.sock")
    p6.SVC_SOCK = os.path.join(out_dir, "svc.sock")
    svc_sock, qmp_sock = p6.SVC_SOCK, p6.QMP_SOCK
    for p in (svc_sock, qmp_sock):
        if os.path.exists(p):
            os.unlink(p)
    if not _port_free(p6.GDB_PORT):
        raise RuntimeError(f"GDB port {p6.GDB_PORT} is already in use")

    proc, flash = _launch(out_dir, p6.GDB_PORT, svc_sock, qmp_sock)
    qmp_s = None
    svc = None
    try:
        _wait_ready(svc_sock, proc)
        qmp_s, qmp_cmd = qmp_connect(qmp_sock, timeout=15.0)
        svc = Service(path=svc_sock, connect_timeout=5.0)
        print(f"ready; private flash={flash}", flush=True)

        _load_module(svc, p6.GDB_PORT, p6.LUMINOL_BIN,
                     p6.TEST_IMG_BUF, p6.TEST_IMG_VA)
        syms = p6.nm_symbols(os.path.join(ROOT, "output/luminol/mod_luminol_menu.elf"))
        p6.syms = syms
        ctx = p6.u32(svc, syms["g_ctx"] | 0x80000000)
        g_cfg = syms["g_cfg"]
        print(f"ctx={ctx:#x} g_cfg={g_cfg:#x}", flush=True)

        hook0 = struct.unpack("<2H", read_bytes(svc, p6.LUT_HOOK_VA | 0x80000000, 4))
        play0 = p6.u16(svc, p6.LUT_PLAY_VA | 0x80000000)
        if hook0 != (0xE92D, 0x43F0) or play0 != 0xD013:
            raise RuntimeError(f"stock hook/play mismatch: {hook0} {play0:#x}")

        sent_before = p6.u16(svc, (p6.SLOT_BASE + 1 * p6.SLOT_SIZE +
                                   p6.SLOT_SENTINEL_OFF) | 0x80000000)
        ret, _ = p6.gdb_call(syms["feat_lut_write_preset"], (ctx, 1, 0))
        sent_after = p6.u16(svc, (p6.SLOT_BASE + 1 * p6.SLOT_SIZE +
                                  p6.SLOT_SENTINEL_OFF) | 0x80000000)
        slot1_magic = p6.u32(svc, (p6.SLOT_BASE + 1 * p6.SLOT_SIZE) | 0x80000000)
        slot_ptr = p6.u32(svc, (p6.LUT_SLOTS_PTR_VA + 4) | 0x80000000)
        print(f"preset CINEWARM -> slot1 ret={ret} sentinel={sent_before:#x}->{sent_after:#x} "
              f"magic={slot1_magic:#x} slot1_ptr={slot_ptr:#x}", flush=True)
        if ret != 0 or sent_after != sent_before or slot1_magic != 0x0001BEEF:
            raise RuntimeError("built-in preset write failed / sentinel moved")

        p6.set_cfg(svc, g_cfg, enable=1, mode=0, play_fix=0)
        ret = p6.apply_lut(svc, ctx, g_cfg)
        hook1 = bytes(read_bytes(svc, p6.LUT_HOOK_VA | 0x80000000, 4))
        play1 = p6.u16(svc, p6.LUT_PLAY_VA | 0x80000000)
        print(f"apply ret={ret} hook={hook1.hex()} play={play1:#x}", flush=True)
        if ret != 0 or play1 != 0xE013 or hook1 == bytes.fromhex("2de9f043"):
            raise RuntimeError("LUT hook install failed")

        y_frame, uv_frame = p6.make_frame()
        write_bytes(svc, p6.LUT_VA_MON_VA | 0x80000000, struct.pack("<I", 1))
        write_bytes(svc, p6.LUT_VA_ID_VA | 0x80000000, struct.pack("<I", 1))
        print(f"va_mon={p6.u32(svc, p6.LUT_VA_MON_VA | 0x80000000)} "
              f"va_id={p6.u32(svc, p6.LUT_VA_ID_VA | 0x80000000)}", flush=True)
        p6.put_frame(svc, y_frame, uv_frame)
        p6.gdb_call(p6.LUT_HOOK_VA, (p6.DESC_PA,), stop_pc=0x068243C4)
        got_y = read_bytes(svc, p6.FRAME_Y_PA, len(y_frame))
        got_uv = read_bytes(svc, p6.FRAME_UV_PA, len(uv_frame))
        t = p6.read_telemetry(svc)
        print(f"frame telemetry {[hex(x) for x in t]}", flush=True)
        print(f"frame telemetry magic={t[0]:#x} calls={t[1]} baked={t[3]} "
              f"is_bw={t[10]} Y_changed={got_y != y_frame} UV_changed={got_uv != uv_frame}",
              flush=True)
        if t[0] != 0x4C55543B or t[1] < 1 or (got_y == y_frame and got_uv == uv_frame):
            raise RuntimeError("LUT bake telemetry/output check failed")

        p6.set_cfg(svc, g_cfg, enable=0)
        ret = p6.apply_lut(svc, ctx, g_cfg)
        hook2 = struct.unpack("<2H", read_bytes(svc, p6.LUT_HOOK_VA | 0x80000000, 4))
        play2 = p6.u16(svc, p6.LUT_PLAY_VA | 0x80000000)
        print(f"restore ret={ret} hook={hook2} play={play2:#x}", flush=True)
        if ret != 0 or hook2 != (0xE92D, 0x43F0) or play2 != 0xD013:
            raise RuntimeError("LUT hook restore failed")

        support.capture_guest_state(svc, os.path.join(out_dir, "guest"),
                                    syms, tag="minimal-p6")
        print("MINIMAL_REPRO_PASS phase=p6", flush=True)
        return 0
    finally:
        try:
            support.capture_guest_state(svc, os.path.join(out_dir, "guest"),
                                        getattr(p6, "syms", None),
                                        tag="minimal-p6-finally")
        except Exception:
            pass
        _stop(proc, qmp_s, svc)


def _p5(out_dir: str) -> int:
    import luminol_phase5_qemu_test as p5
    p5.OUT_DIR = out_dir
    os.makedirs(out_dir, exist_ok=True)
    svc_sock = os.path.join(out_dir, "svc.sock")
    qmp_sock = os.path.join(out_dir, "qmp.sock")
    gdb_port = 12398
    for p in (svc_sock, qmp_sock):
        if os.path.exists(p):
            os.unlink(p)
    if not _port_free(gdb_port):
        raise RuntimeError(f"GDB port {gdb_port} is already in use")

    proc, flash = _launch(out_dir, gdb_port, svc_sock, qmp_sock)
    qmp_s = None
    svc = None
    try:
        _wait_ready(svc_sock, proc)
        qmp_s, qmp_cmd = qmp_connect(qmp_sock, timeout=15.0)
        svc = Service(path=svc_sock, connect_timeout=5.0)
        print(f"ready; private flash={flash}", flush=True)
        _load_module(svc, gdb_port, p5.LUMINOL_BIN,
                     p5.TEST_IMG_BUF, p5.TEST_IMG_VA)

        for _ in range(5):
            p5.send_key(qmp_cmd, "backspace", 400, 1.5)
            p5.send_key(qmp_cmd, "a", 400, 4.0)
            shot = p5.screendump_png(qmp_cmd, "repro_liveview.png")
            from PIL import Image
            im = Image.open(shot).convert("RGB")
            bright = sum(1 for y in range(585, 630, 2)
                         for x in range(120, 170, 2)
                         if sum(im.getpixel((x, y))) > 500)
            if bright > 50:
                break

        menu = False
        for _ in range(10):
            p5.send_key(qmp_cmd, "ret", 400, 2.5)
            shot = p5.screendump_png(qmp_cmd, "repro_mainmenu.png")
            from PIL import Image
            r, g, b = Image.open(shot).convert("RGB").getpixel((60, 355))
            if r < 10 and g < 10 and b < 10:
                menu = True
                break
        if not menu:
            raise RuntimeError("official Main Menu did not open")
        time.sleep(0.8)

        highlighted = False
        for _ in range(4):
            p5.send_key(qmp_cmd, "down", 550, 1.4)
            shot = p5.screendump_png(qmp_cmd, "repro_highlight.png")
            from PIL import Image
            r, g, b = Image.open(shot).convert("RGB").getpixel((650, 520))
            print(f"highlight (650,520)=({r},{g},{b})", flush=True)
            if r > 200 and g > 140 and b < 60:
                highlighted = True
                break
        if not highlighted:
            raise RuntimeError("could not highlight '在线使用手册 / 原神，启动!' row")

        entered = False
        for _ in range(3):
            p5.send_key(qmp_cmd, "ret", 500, 1.5)
            if read_diag(svc)["reserved"][4] != 0:
                entered = True
                break
        if not entered:
            p5.screendump_png(qmp_cmd, "repro_cc_failed.png")
            raise RuntimeError(
                f"Luminol Control Center did not open: {read_diag(svc)['reserved']}"
            )
        p5.screendump_png(qmp_cmd, "repro_cc.png")

        # Hub row 0 -> row 7 "Save to eep_ow & Exit".
        for _ in range(7):
            p5.send_key(qmp_cmd, "down", 320, 0.9)
        p5.send_key(qmp_cmd, "ret", 500, 3.5)
        p5.wait_for_official_menu_frame(qmp_cmd, "p5_8d_repro.png")

        stats = support.image_stats(os.path.join(out_dir, "p5_8d_repro.png"))
        print("p5_8d stats:", stats, flush=True)
        if stats.get("error"):
            raise RuntimeError(f"p5_8d stats failed: {stats['error']}")
        if stats["mean_all"] < 10.0:
            raise RuntimeError(f"p5_8d looks like an error dialog: {stats}")

        syms = p5.nm_symbols(os.path.join(ROOT, "output/luminol/mod_luminol_menu.elf"))
        support.capture_guest_state(svc, os.path.join(out_dir, "guest"),
                                    syms, tag="minimal-p5")
        print("MINIMAL_REPRO_PASS phase=p5", flush=True)
        return 0
    finally:
        try:
            support.capture_guest_state(svc, os.path.join(out_dir, "guest"),
                                        None, tag="minimal-p5-finally")
        except Exception:
            pass
        _stop(proc, qmp_s, svc)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--phase", choices=("p5", "p6"), default="p6")
    ap.add_argument("--out-dir", default=None)
    args = ap.parse_args()
    out_dir = args.out_dir or os.path.join(
        "/tmp", f"luminol_repro_{args.phase}_{_timestamp()}")
    os.makedirs(out_dir, exist_ok=True)
    print(f"minimal repro phase={args.phase} out_dir={out_dir}", flush=True)
    try:
        if args.phase == "p6":
            return _p6(out_dir)
        return _p5(out_dir)
    except Exception:
        print("\nMINIMAL_REPRO_FAIL", flush=True)
        traceback.print_exc()
        print(f"evidence kept in {out_dir}", flush=True)
        return 1


if __name__ == "__main__":
    sys.exit(main())

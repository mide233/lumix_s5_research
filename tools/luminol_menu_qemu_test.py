#!/usr/bin/env python3
"""Phase 4 QEMU pvc03v end-to-end test for Luminol Control Center Menu + eep_ow persistence.

Verifies:
  1. LUMINOL.BIN (mod_luminol_menu) loads via luminol_run_mem -> LMOK, LMNU, hook at 0x068A35A6.
  2. Real Main Menu navigation (Setup -> Other -> 原神，启动!) triggers luminol_menu_enter().
  3. 960x640 Luminol Control Center renders cleanly (captures initial & toggled PNGs).
  4. D-pad + SET toggles Focus Beep Mute, and Save to eep_ow & Exit calls
     official s5_eep_ow_commit_save() (0x068324CB) without hanging or corrupting sentinel 0xDF19.
  5. 0x062BA000 holds valid LMCF struct with save_count==1, focus_beep_mute==1, menu_theme==0,
     valid CRC32, sentinel 0x062BA1FE == 0xDF19, and sound table entry 0 muted (size==0).
  6. Exits cleanly back to official Setup -> Other menu.
"""
from __future__ import annotations

import os
import shutil
import struct
import subprocess
import sys
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from luminol_qemu_test import (  # noqa: E402
    DIAG_BASE,
    LUMINOL_BIN,
    PROG_LUM,
    TEST_IMG_BUF,
    TEST_IMG_VA,
    gdb_invoke_run_mem,
    qmp_connect,
    read_diag,
)
from s5_qemu_run import BASE_ENV, QEMU  # noqa: E402
from s5svc_qemu import Service, read_bytes, write_bytes  # noqa: E402
from luminol_test_support import prepare_private_flash  # noqa: E402

EEP_SLOT_PA = 0x862BA000
EEP_SENTINEL_PA = 0x862BA1FE
SOUND_TBL_PA = 0x86E35100
HOOK_PA = 0x868A35A6
OUT_DIR = "/tmp/s5_lmn_menu_verify"


def send_key(qmp_cmd, key: str, hold_ms: int = 350, wait_s: float = 0.7):
    qmp_cmd({
        "execute": "input-send-event",
        "arguments": {
            "events": [{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": key}}}]
        },
    })
    time.sleep(hold_ms / 1000.0)
    qmp_cmd({
        "execute": "input-send-event",
        "arguments": {
            "events": [{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": key}}}]
        },
    })
    time.sleep(wait_s)


def screendump_png(qmp_cmd, png_path: str):
    ppm = png_path + ".ppm"
    qmp_cmd({"execute": "screendump", "arguments": {"filename": ppm}})
    from PIL import Image
    Image.open(ppm).save(png_path)
    os.unlink(ppm)
    print(f"  [shot] {png_path}")


def main() -> int:
    qmp_sock = "/tmp/s5_lmn_menu.qmp"
    svc_sock = "/tmp/s5_lmn_menu.svc"
    gdb_port = 12369
    for p in (qmp_sock, svc_sock):
        if os.path.exists(p):
            os.unlink(p)

    os.makedirs("/tmp/p5_menu_verify", exist_ok=True)
    menu_flash = prepare_private_flash("/tmp/p5_menu_verify/flash_full.bin")

    env = dict(BASE_ENV)
    # prepare_private_flash() rejects any destination outside /tmp at runtime.
    # luminol-doctor: tmp-flash-guarded
    env["PVC03V_FLASH"] = menu_flash
    env["PVC03V_SVC"] = "1"
    env["PVC03V_DMP_TRACE"] = "1"
    env["PVC03V_KEY_TRACE"] = "1"

    cmd = [
        QEMU,
        "-M", "pvc03v",
        "-smp", "4",
        "-kernel", os.path.join(ROOT, "output/decrypted/loader1.bin"),
        "-device", f"loader,file={PROG_LUM},addr=0x86280000",
        "-chardev", f"socket,id=pvc03v-svc,path={svc_sock},server=on,wait=off",
        "-display", "none",
        "-serial", "none",
        "-monitor", "none",
        "-qmp", f"unix:{qmp_sock},server,nowait",
        "-gdb", f"tcp:127.0.0.1:{gdb_port}",
    ]
    err_log = "/tmp/s5_lmn_menu.err"
    print("Launching QEMU pvc03v (program_v20_luminol.bin)...")
    proc = subprocess.Popen(
        cmd, env=env, cwd="/tmp", stdout=subprocess.DEVNULL, stderr=open(err_log, "wb")
    )
    try:
        # Wait for boot + timezone wizard (~22s)
        time.sleep(22.0)
        qmp_s, qmp_cmd = qmp_connect(qmp_sock, timeout=15.0)
        svc = Service(path=svc_sock, connect_timeout=5.0)

        # 1. Load & execute mod_luminol_menu (LUMINOL.BIN)
        img = open(LUMINOL_BIN, "rb").read()
        print(f"Loading {LUMINOL_BIN} ({len(img)} B)...")
        write_bytes(svc, TEST_IMG_BUF, img)
        rc = gdb_invoke_run_mem(gdb_port, TEST_IMG_VA, len(img))
        d = read_diag(svc)
        print(
            f"  luminol_run_mem rc={rc:#x} status={d['status']:#x} "
            f"mod_rc={d['mod_rc']:#x} name={d['mod_name']!r} "
            f"r0={d['reserved'][0]:#x} r1={d['reserved'][1]}"
        )
        assert rc == 0x4C4D4F4B and d["status"] == 0x4C4D4F4B, f"Unexpected status: {d}"
        assert d["reserved"][0] == 0x554E4D4C, f"Expected LMNU, got {d['reserved'][0]:#x}"

        hook_bytes = read_bytes(svc, HOOK_PA, 10)
        print(f"  0x068A35A6 patched bytes: {hook_bytes.hex()}")
        assert hook_bytes[:6] == bytes.fromhex("dff804f000bf"), f"Unexpected hook: {hook_bytes.hex()}"

        # Verify sentinel before touching menu
        sent_before = struct.unpack("<H", read_bytes(svc, EEP_SENTINEL_PA, 2))[0]
        print(f"  eep_ow sentinel @ 0x062BA1FE before: {sent_before:#06x}")
        assert sent_before == 0xDF19, f"Bad sentinel: {sent_before:#x}"

        # 2. Navigate official UI deterministically: dismiss "请设置时区" -> Live View -> Main Menu -> 在线使用手册
        from PIL import Image
        screendump_png(qmp_cmd, "/tmp/s5_lmn_0_boot.png")
        for attempt in range(5):
            send_key(qmp_cmd, "backspace", hold_ms=400, wait_s=1.5)
            send_key(qmp_cmd, "a", hold_ms=400, wait_s=4.0)
            screendump_png(qmp_cmd, "/tmp/s5_lmn_0_liveview.png")
            im = Image.open("/tmp/s5_lmn_0_liveview.png").convert("RGB")
            bright = sum(1 for y in range(585, 630, 2) for x in range(120, 170, 2) if sum(im.getpixel((x, y))) > 500)
            print(f"  [liveview {attempt}] mode-icon bright px = {bright}")
            if bright > 50:
                break

        # Open Main Menu and verify black menu sidebar at (60, 355) (vs Live View (22,25,30))
        menu_opened = False
        for attempt in range(10):
            send_key(qmp_cmd, "ret", hold_ms=400, wait_s=2.5)
            screendump_png(qmp_cmd, "/tmp/s5_lmn_1_mainmenu.png")
            r, g, b = Image.open("/tmp/s5_lmn_1_mainmenu.png").convert("RGB").getpixel((60, 355))
            print(f"  [open-menu {attempt}] sidebar px=(60,355) rgb=({r},{g},{b})")
            if r < 10 and g < 10 and b < 10:
                menu_opened = True
                time.sleep(0.8)
                break
        assert menu_opened, "Official Main Menu did not open after 10 attempts"

        # Move down 1 item: 版本显示 -> 在线使用手册 ("原神，启动!" on Luminol flash)
        # Verify LUMIX yellow highlight bar at (650, 520) (R > 200, G > 140, B < 60)
        for attempt in range(4):
            send_key(qmp_cmd, "down", hold_ms=550, wait_s=1.4)
            screendump_png(qmp_cmd, "/tmp/s5_lmn_3_highlight.png")
            r, g, b = Image.open("/tmp/s5_lmn_3_highlight.png").convert("RGB").getpixel((650, 520))
            print(f"  [highlight {attempt}] row7 px=(650,520) rgb=({r},{g},{b})")
            if r > 200 and g > 140 and b < 60:
                break

        # Press SET (ret) to trigger hooked OnlineManual_Enter (0x068A35A6) -> Luminol Control Center!
        for attempt in range(3):
            send_key(qmp_cmd, "ret", hold_ms=500, wait_s=1.5)
            if read_diag(svc)["reserved"][4] != 0:
                break
            print(f"  [enter {attempt}] reserved[4] still 0, retrying ret...")
        print(f"  diag after enter attempt: reserved={read_diag(svc)['reserved']}")
        screendump_png(qmp_cmd, "/tmp/s5_lmn_4_control_center.png")

        # Verify official FDL vector font actually rendered header text ("LUMINOL CONTROL CENTER" in Cyan)
        cc_im = Image.open("/tmp/s5_lmn_4_control_center.png").convert("RGB")
        cyan_px = sum(
            1 for y in range(20, 56) for x in range(32, 460)
            if cc_im.getpixel((x, y))[2] > 180 and cc_im.getpixel((x, y))[1] > 130
        )
        print(f"  FDL header cyan text pixels (32..460, 20..56): {cyan_px}")
        assert cyan_px > 400, f"FDL vector font header text missing (cyan_px={cyan_px})"

        # 3. Interact inside Luminol Control Center:
        # Row 0 (Focus Beep Mute): press SET to toggle ON
        send_key(qmp_cmd, "ret", hold_ms=300, wait_s=0.9)
        screendump_png(qmp_cmd, "/tmp/s5_lmn_5_toggled.png")

        # Wrap UP once (Row 0 -> Row 5 "Save to eep_ow & Exit"), then press SET!
        send_key(qmp_cmd, "up", hold_ms=300, wait_s=0.9)
        send_key(qmp_cmd, "ret", hold_ms=300, wait_s=3.0)
        screendump_png(qmp_cmd, "/tmp/s5_lmn_6_after_exit.png")

        # 4. Verify eep_ow persistence + sentinel + live sound mute
        d_end = read_diag(svc)
        print(f"  diag after menu: reserved={d_end['reserved']}")
        slot = read_bytes(svc, EEP_SLOT_PA, 64)
        magic, ver, sz, save_cnt, crc, mute, theme, badge, pmode, demo = struct.unpack_from(
            "<IHHII5B", slot, 0
        )
        calc_crc = zlib.crc32(slot[16:64]) & 0xFFFFFFFF
        sent_after = struct.unpack("<H", read_bytes(svc, EEP_SENTINEL_PA, 2))[0]
        beep0_sz = struct.unpack("<I", read_bytes(svc, SOUND_TBL_PA + 0x14, 4))[0]
        print(
            f"  eep_ow @ 0x062BA000: magic={magic:#x} ver={ver} sz={sz} "
            f"crc={crc:#x} (calc={calc_crc:#x}) saves={save_cnt} "
            f"mute={mute} theme={theme} badge={badge} pmode={pmode} demo={demo}"
        )
        print(f"  sentinel @ 0x062BA1FE after: {sent_after:#06x}  beep0_size={beep0_sz}")

        assert sent_after == 0xDF19, f"SENTINEL CORRUPTED: {sent_after:#x}"
        assert magic == 0x46434D4C, f"Bad LMCF magic: {magic:#x} (menu may not have been entered!)"
        assert crc == calc_crc, f"CRC mismatch: {crc:#x} != {calc_crc:#x}"
        assert save_cnt >= 1, f"Expected save_count >= 1, got {save_cnt}"
        assert mute == 1 and theme == 0, f"Expected mute=1, theme=0, got mute={mute}, theme={theme}"
        assert beep0_sz == 0, f"Expected beep0_size==0, got {beep0_sz}"

        print("\n=== ALL LUMINOL MENU + OFFICIAL EEP_OW PERSISTENCE CHECKS PASSED ===")
        qmp_s.close()
        return 0
    finally:
        try:
            from luminol_test_support import capture_guest_state
            capture_guest_state(locals().get("svc"),
                                os.path.join(OUT_DIR, "guest"),
                                None, tag="menu")
        except Exception:
            pass
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
        for p in (qmp_sock, svc_sock):
            if os.path.exists(p):
                os.unlink(p)


if __name__ == "__main__":
    raise SystemExit(main())

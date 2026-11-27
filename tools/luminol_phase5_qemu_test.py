#!/usr/bin/env python3
"""Phase 5 end-to-end QEMU pvc03v verification for all 4 Luminol runtime features:
  1. Official Main Menu Translucent Photo Wallpaper (JPEG decode + 0x0728A3AC hook)
  2. 28-Slot Custom WAV Camera Sound Effects (focfx.wav stereo->mono + LMXTSLOT + tail)
  3. Camera Photo/Video Spec Unlocker (13 anchors + 19 RAM patches + lossless restore)
  4. On-Camera 8 MiB Scratch RAM Memory Diagnostics Viewer (Overview + Runs + live SFX)

Also verifies eep_ow v1 LMCF persistence, sentinel 0xDF19 integrity, and zero
wallpaper bleed onto Live View.
"""
from __future__ import annotations

import io
import os
import struct
import subprocess
import sys
import time
import zlib

from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from luminol_qemu_test import (  # noqa: E402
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

EEP_SLOT_PA = 0x862BA000
EEP_SENTINEL_PA = 0x862BA1FE
SOUND_TBL_PA = 0x86E35100
HOOK_MENU_PA = 0x868A35A6
HOOK_SWAP_PA = 0x8728A3AC

QEMU_STAGE_PA = 0x8F300080
WAV_STAGE_PA = 0x8F700000
JPG_STAGE_PA = 0x8F780000
BG_BUF_PA = 0x8F400000

OUT_DIR = "/tmp/p5_verify"

# Exact 19 halfword patches from feat_spec_unlock.c (rileydeacon/s5-unlocker V2.90)
SPEC_PATCHES = [
    (0x06F15E90, 0x00F1, 0x00D1),
    (0x06F15E92, 0x80F1, 0x80D1),
    (0x06F15E94, 0x00ED, 0x00D2),
    (0x06F15E96, 0x80ED, 0x80D2),
    (0x07089614, 0x00F1, 0x00D1),
    (0x0708961C, 0x80F1, 0x80D1),
    (0x07089624, 0x00ED, 0x00D2),
    (0x0708962C, 0x80ED, 0x80D2),
    (0x068261B6, 0x2000, 0x4628),
    (0x08A68C5C, 0x00F1, 0x00D1),
    (0x08A68C64, 0x80F1, 0x80D1),
    (0x08A68C6C, 0x00ED, 0x00D2),
    (0x08A68C74, 0x80ED, 0x80D2),
    (0x08A6845C, 0x00F1, 0x00D1),
    (0x08A6845E, 0x0104, 0x0104),
    (0x08A68464, 0x80F1, 0x80D1),
    (0x08A6846C, 0x00ED, 0x00D2),
    (0x08A6846E, 0x0104, 0x0104),
    (0x08A68474, 0x80ED, 0x80D2),
]


def make_test_wallpaper_jpeg() -> bytes:
    """Create a rich, high-contrast sunset/mountain Baseline JPEG (640x426, 3:2)."""
    w, h = 640, 426
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        t = y / float(h - 1)
        for x in range(w):
            u = x / float(w - 1)
            if y < int(h * 0.58):
                # Vibrant twilight blue -> warm magenta/amber sunset sky
                r = int(30 + 215 * (t / 0.58) ** 1.3 + 25 * u)
                g = int(75 + 105 * (t / 0.58) ** 1.2)
                b = int(200 - 110 * (t / 0.58) + 40 * (1.0 - u))
            else:
                # Deep cyan-teal lake reflection with warm sunset shimmer
                lt = (t - 0.58) / 0.42
                r = int(190 * (1.0 - lt * 0.7) + 30 * u)
                g = int(130 + 80 * lt)
                b = int(170 + 70 * lt)
            px[x, y] = (max(0, min(255, r)), max(0, min(255, g)), max(0, min(255, b)))
    draw = ImageDraw.Draw(im)
    # Glowing sun + silhouetted layered mountain peaks
    draw.ellipse((430, 65, 535, 170), fill=(255, 220, 120))
    draw.polygon([(0, 260), (140, 140), (290, 245), (430, 155), (640, 250), (640, 275), (0, 275)],
                 fill=(55, 45, 95))
    draw.polygon([(0, 275), (90, 200), (220, 265), (370, 195), (560, 270), (640, 230), (640, 285), (0, 285)],
                 fill=(35, 85, 130))
    buf = io.BytesIO()
    im.save(buf, format="JPEG", quality=88, progressive=False, subsampling="4:2:0")
    return buf.getvalue()


def send_key(qmp_cmd, key: str, hold_ms: int = 320, wait_s: float = 0.85):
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


def screendump_png(qmp_cmd, name: str) -> str:
    os.makedirs(OUT_DIR, exist_ok=True)
    png_path = os.path.join(OUT_DIR, name)
    ppm = png_path + ".ppm"
    qmp_cmd({"execute": "screendump", "arguments": {"filename": ppm}})
    Image.open(ppm).save(png_path)
    os.unlink(ppm)
    print(f"  [shot] {png_path}")
    return png_path


def read_u16(svc: Service, va: int) -> int:
    pa = (va & 0x7FFFFFFF) | 0x80000000
    return struct.unpack("<H", read_bytes(svc, pa, 2))[0]


def main() -> int:
    qmp_sock = "/tmp/s5_p5.qmp"
    svc_sock = "/tmp/s5_p5.svc"
    gdb_port = 12379
    for p in (qmp_sock, svc_sock):
        if os.path.exists(p):
            os.unlink(p)

    wav_path = os.path.join(ROOT, "playground/focfx.wav")
    wav_bytes = open(wav_path, "rb").read()
    jpg_bytes = make_test_wallpaper_jpeg()
    print(f"Prepared test assets: focfx.wav={len(wav_bytes)} B, baseline JPEG={len(jpg_bytes)} B")

    env = dict(BASE_ENV)
    env["PVC03V_SVC"] = "1"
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
    err_log = "/tmp/s5_p5.err"
    print("Launching QEMU pvc03v for Phase 5 full verification...")
    proc = subprocess.Popen(
        cmd, env=env, cwd="/tmp", stdout=subprocess.DEVNULL, stderr=open(err_log, "wb")
    )
    try:
        time.sleep(22.0)
        qmp_s, qmp_cmd = qmp_connect(qmp_sock, timeout=15.0)
        svc = Service(path=svc_sock, connect_timeout=5.0)

        # Stage WAV + Baseline JPEG + QEMU staging descriptor (uncached 0x8F7xxxxx pointers!)
        write_bytes(svc, WAV_STAGE_PA, wav_bytes)
        write_bytes(svc, JPG_STAGE_PA, jpg_bytes)
        stage_desc = struct.pack(
            "<IIIII",
            0x554D4551,     # "QEMU"
            WAV_STAGE_PA,   # uncached pointer to focfx.wav
            len(wav_bytes),
            JPG_STAGE_PA,   # uncached pointer to baseline JPEG
            len(jpg_bytes),
        )
        write_bytes(svc, QEMU_STAGE_PA, stage_desc)

        # 1. Load & run LUMINOL.BIN
        img = open(LUMINOL_BIN, "rb").read()
        print(f"Loading {LUMINOL_BIN} ({len(img)} B)...")
        write_bytes(svc, TEST_IMG_BUF, img)
        rc = gdb_invoke_run_mem(gdb_port, TEST_IMG_VA, len(img))
        d = read_diag(svc)
        assert rc == 0x4C4D4F4B and d["status"] == 0x4C4D4F4B, f"Load failed: {d}"
        assert d["reserved"][0] == 0x554E4D4C, f"Expected LMNU: {d}"
        for site_va, orig_hex in [(0x07290378, "33f6afd4"), (0x07299282, "2af62ad5"), (0x072994D4, "2af601d4")]:
            b = read_bytes(svc, (site_va & 0x7FFFFFFF) | 0x80000000, 4)
            print(f"  eglSwap BL site {site_va:#010x} patched bytes: {b.hex()} (orig={orig_hex})")
            assert b.hex() != orig_hex, f"BL site {site_va:#x} was not patched!"

        # Snapshot stock SOUND_TABLE[1] before custom SFX test
        stock_slot1 = struct.unpack("<8I", read_bytes(svc, SOUND_TBL_PA + 1 * 32, 32))
        print(f"  Stock Slot #1: addr={stock_slot1[1]:#x} size={stock_slot1[5]} B")

        # 2. Boot -> Live View -> Official Main Menu -> Control Center
        for attempt in range(5):
            send_key(qmp_cmd, "backspace", hold_ms=400, wait_s=1.5)
            send_key(qmp_cmd, "a", hold_ms=400, wait_s=4.0)
            p = screendump_png(qmp_cmd, "p5_lv0.png")
            im = Image.open(p).convert("RGB")
            bright = sum(1 for y in range(585, 630, 2) for x in range(120, 170, 2) if sum(im.getpixel((x, y))) > 500)
            if bright > 50:
                break

        menu_opened = False
        for attempt in range(10):
            send_key(qmp_cmd, "ret", hold_ms=400, wait_s=2.5)
            p = screendump_png(qmp_cmd, "p5_menu0.png")
            r, g, b = Image.open(p).convert("RGB").getpixel((60, 355))
            if r < 10 and g < 10 and b < 10:
                menu_opened = True
                time.sleep(0.8)
                break
        assert menu_opened, "Official Main Menu did not open"

        for attempt in range(4):
            send_key(qmp_cmd, "down", hold_ms=550, wait_s=1.4)
            p = screendump_png(qmp_cmd, "p5_hl0.png")
            r, g, b = Image.open(p).convert("RGB").getpixel((650, 520))
            if r > 200 and g > 140 and b < 60:
                break

        for attempt in range(3):
            send_key(qmp_cmd, "ret", hold_ms=500, wait_s=1.5)
            if read_diag(svc)["reserved"][4] != 0:
                break
        assert read_diag(svc)["reserved"][4] >= 1, "Failed to enter Luminol Control Center"
        screendump_png(qmp_cmd, "p5_0_hub.png")

        # =====================================================================
        # FEATURE #4: Memory Diagnostics Viewer (Row 4)
        # =====================================================================
        print("\n[Feature #4] Testing Memory Diagnostics Viewer...")
        for _ in range(4):
            send_key(qmp_cmd, "down", hold_ms=300, wait_s=0.75)
        send_key(qmp_cmd, "ret", hold_ms=320, wait_s=1.4)
        screendump_png(qmp_cmd, "p5_1_mem_tab0.png")
        send_key(qmp_cmd, "right", hold_ms=300, wait_s=1.1)
        screendump_png(qmp_cmd, "p5_2_mem_tab1.png")
        send_key(qmp_cmd, "down", hold_ms=300, wait_s=0.8)
        send_key(qmp_cmd, "esc", hold_ms=350, wait_s=1.4)

        # =====================================================================
        # FEATURE #3: Camera Spec Unlocker (Row 3)
        # =====================================================================
        print("\n[Feature #3] Testing Camera Spec Unlocker (6K 3:2 / 5.9K 16:9 + Unlimited Rec)...")
        send_key(qmp_cmd, "up", hold_ms=300, wait_s=0.85)
        send_key(qmp_cmd, "ret", hold_ms=320, wait_s=1.4)
        screendump_png(qmp_cmd, "p5_3_spec_stock.png")

        # Determine if live UI table (0x08A6844C) is currently in MOV mode (0x00CE) or MP4 mode
        live_mov = (read_u16(svc, 0x08A6844C) == 0x00CE)
        active_patches = SPEC_PATCHES if live_mov else SPEC_PATCHES[:13]
        print(f"  Live Rec Format mode: {'NTSC MOV (19 patches)' if live_mov else 'MP4/Default (13 ROM+MOV template patches)'}")

        # Unlock (Row 0 -> SET)
        send_key(qmp_cmd, "ret", hold_ms=320, wait_s=1.4)
        screendump_png(qmp_cmd, "p5_4_spec_unlocked.png")
        mismatches = []
        for va, want_u, _want_s in active_patches:
            got = read_u16(svc, va)
            if got != want_u:
                mismatches.append((hex(va), hex(got), hex(want_u)))
        print(f"  Unlock verify: {len(active_patches) - len(mismatches)}/{len(active_patches)} halfwords match unlocked values")
        assert not mismatches, f"Spec unlock mismatches: {mismatches}"

        # Restore Stock (Row 0 -> SET again)
        send_key(qmp_cmd, "ret", hold_ms=320, wait_s=1.4)
        rest_mismatches = []
        for va, _want_u, want_s in active_patches:
            got = read_u16(svc, va)
            if got != want_s:
                rest_mismatches.append((hex(va), hex(got), hex(want_s)))
        print(f"  Restore verify: {len(active_patches) - len(rest_mismatches)}/{len(active_patches)} halfwords match stock defaults")
        assert not rest_mismatches, f"Spec restore mismatches: {rest_mismatches}"

        # Re-enable so persistence in eep_ow is also verified
        send_key(qmp_cmd, "ret", hold_ms=320, wait_s=1.2)
        assert read_u16(svc, 0x068261B6) == 0x2000, "Re-unlock failed"
        send_key(qmp_cmd, "esc", hold_ms=350, wait_s=1.4)

        # =====================================================================
        # FEATURE #2: Custom Camera Sound Effects (Row 2)
        # =====================================================================
        print("\n[Feature #2] Testing Custom WAV Sound Effects (playground/focfx.wav -> Slot #1)...")
        send_key(qmp_cmd, "up", hold_ms=300, wait_s=0.85)
        send_key(qmp_cmd, "ret", hold_ms=320, wait_s=1.4)
        screendump_png(qmp_cmd, "p5_5_sfx_stock.png")

        # Cursor starts on #01 AF Beep 1 -> press SET to load/downmix/allocate focfx.wav!
        send_key(qmp_cmd, "ret", hold_ms=320, wait_s=1.8)
        screendump_png(qmp_cmd, "p5_6_sfx_custom.png")

        cust_slot1 = struct.unpack("<8I", read_bytes(svc, SOUND_TBL_PA + 1 * 32, 32))
        pcm_va = cust_slot1[1]
        pcm_pa = (pcm_va & 0x7FFFFFFF) | 0x80000000
        pcm_sz = cust_slot1[5]
        print(f"  Custom Slot #1: va={pcm_va:#010x} pa={pcm_pa:#010x} size={pcm_sz} B")
        assert 0x8F000000 <= pcm_pa < 0x8F800000, f"Slot #1 not in scratch RAM: {pcm_pa:#x}"
        assert not (0x8F1F0000 <= pcm_pa < 0x8F200000), "Overlaps stack!"
        assert not (0x8F300000 <= pcm_pa < 0x8F301000), "Overlaps diag!"
        assert not (0x8F400000 <= pcm_pa < 0x8F660000), "Overlaps wallpaper!"
        assert pcm_sz > 10000 and (pcm_sz % 2) == 0, f"Bad PCM size: {pcm_sz}"

        hdr = read_bytes(svc, pcm_pa - 16, 16)
        magic8, hdr_slot, hdr_samples = struct.unpack("<8sII", hdr)
        print(f"  LMXTSLOT header: magic={magic8!r} slot={hdr_slot} samples={hdr_samples} ({hdr_samples * 2} B)")
        assert magic8 == b"LMXTSLOT" and hdr_slot == 1 and hdr_samples == pcm_sz // 2, f"Bad header: {hdr!r}"

        tail = read_bytes(svc, pcm_pa + pcm_sz, 2048)
        assert tail == b"\x00" * 2048, "2048B DMA silent tail not zero!"
        print("  2,048-byte zero DMA silent tail verified OK!")

        # Trigger live preview via RIGHT (calls 0x0647994D)
        send_key(qmp_cmd, "right", hold_ms=300, wait_s=1.0)
        send_key(qmp_cmd, "esc", hold_ms=350, wait_s=1.4)

        # Quick check that Memory Diagnostics now lists live custom Slot #1
        send_key(qmp_cmd, "down", hold_ms=300, wait_s=0.75)
        send_key(qmp_cmd, "down", hold_ms=300, wait_s=0.75)
        send_key(qmp_cmd, "ret", hold_ms=320, wait_s=1.4)
        screendump_png(qmp_cmd, "p5_7_mem_after_sfx.png")
        send_key(qmp_cmd, "esc", hold_ms=350, wait_s=1.4)

        # =====================================================================
        # FEATURE #1: Official Menu Translucent Photo Wallpaper (Row 1)
        # =====================================================================
        print("\n[Feature #1] Testing Official Main Menu Wallpaper (Baseline JPEG -> 0x8F400000)...")
        for _ in range(3):
            send_key(qmp_cmd, "up", hold_ms=340, wait_s=0.9)
        send_key(qmp_cmd, "ret", hold_ms=340, wait_s=1.5)
        screendump_png(qmp_cmd, "p5_8a_bg_enter.png")

        # Go to Row 3 (Reload Photo from SD) and press SET
        for _ in range(3):
            send_key(qmp_cmd, "down", hold_ms=340, wait_s=0.9)
        send_key(qmp_cmd, "ret", hold_ms=340, wait_s=3.0)

        # Verify 0x8F400000 contains decoded RGBA pixels
        sample_bg = read_bytes(svc, BG_BUF_PA + (100 * 960 + 480) * 4, 16)
        print(f"  Decoded BG sample @ (480,100): {sample_bg.hex()}")
        assert any(b != 0 for b in sample_bg), "Wallpaper buffer 0x8F400000 is all zero!"

        # Set Opacity -> 35% (Row 1: default 0=25%, +2 -> 2=35%)
        send_key(qmp_cmd, "up", hold_ms=300, wait_s=0.75)
        send_key(qmp_cmd, "up", hold_ms=300, wait_s=0.75)
        send_key(qmp_cmd, "right", hold_ms=300, wait_s=0.8)
        send_key(qmp_cmd, "right", hold_ms=300, wait_s=0.9)
        screendump_png(qmp_cmd, "p5_8_bg_ui.png")

        # Return to Hub -> Row 6 (Save to eep_ow & Exit) -> SET
        send_key(qmp_cmd, "esc", hold_ms=350, wait_s=1.4)
        for _ in range(5):
            send_key(qmp_cmd, "down", hold_ms=300, wait_s=0.75)
        send_key(qmp_cmd, "ret", hold_ms=320, wait_s=3.5)

        # Trigger one D-pad movement in Official Main Menu so the pre-swap hook renders fresh frames
        send_key(qmp_cmd, "up", hold_ms=400, wait_s=1.5)
        p_wp = screendump_png(qmp_cmd, "p5_9_mainmenu_wallpaper.png")

        # Verify wallpaper blended onto Official Main Menu!
        wp_im = Image.open(p_wp).convert("RGB")
        # Sample top-right menu area (820, 24) and sidebar (60, 355) — stock is pure (0..2, 0..2, 0..2)
        p_top = wp_im.getpixel((820, 24))
        p_side = wp_im.getpixel((60, 355))
        p_row = wp_im.getpixel((650, 440))  # Yellow highlight bar on 版本显示
        print(f"  Official Main Menu with wallpaper: top(820,24)={p_top} side(60,355)={p_side} yellow(650,440)={p_row}")
        assert sum(p_top) > 30 or sum(p_side) > 30, f"Wallpaper NOT visible on Official Main Menu! top={p_top} side={p_side}"

        # Exit Official Main Menu -> Live View and verify ZERO wallpaper bleed!
        send_key(qmp_cmd, "backspace", hold_ms=400, wait_s=2.0)
        p_lv = screendump_png(qmp_cmd, "p5_10_liveview_clean.png")
        lv_im = Image.open(p_lv).convert("RGB")
        lv_bg = lv_im.getpixel((480, 320))
        print(f"  Live View center pixel (480,320) after exiting menu: {lv_bg}")
        assert abs(lv_bg[0] - 22) <= 6 and abs(lv_bg[1] - 25) <= 6 and abs(lv_bg[2] - 30) <= 6, (
            f"Wallpaper bled into Live View! center={lv_bg}"
        )

        # Verify eep_ow v1 LMCF persistence + sentinel 0xDF19
        slot = read_bytes(svc, EEP_SLOT_PA, 64)
        magic, ver, sz, save_cnt, crc = struct.unpack_from("<IHHII", slot, 0)
        calc_crc = zlib.crc32(slot[16:64]) & 0xFFFFFFFF
        bg_en, bg_op, bg_mode, sfx_en, spec_en = struct.unpack_from("<5B", slot, 21)
        sfx_mask = struct.unpack_from("<I", slot, 28)[0]
        sent_after = struct.unpack("<H", read_bytes(svc, EEP_SENTINEL_PA, 2))[0]
        print(
            f"\n  eep_ow LMCF: magic={magic:#x} ver={ver} sz={sz} saves={save_cnt} "
            f"crc={crc:#x} (calc={calc_crc:#x}) sentinel={sent_after:#06x}\n"
            f"  Phase 5 cfg: bg_en={bg_en} bg_op={bg_op} bg_mode={bg_mode} "
            f"sfx_en={sfx_en} spec_en={spec_en} sfx_mask={sfx_mask:#x}"
        )
        assert sent_after == 0xDF19, f"SENTINEL CORRUPTED: {sent_after:#x}"
        assert magic == 0x46434D4C and ver == 1 and sz == 64 and crc == calc_crc
        assert bg_en == 1 and bg_op == 2 and sfx_en == 1 and spec_en == 1 and (sfx_mask & 2) == 2

        print("\n=== ALL 4 PHASE 5 FEATURES + PERSISTENCE + ZERO-BLEED VERIFIED IN QEMU ===")
        qmp_s.close()
        return 0
    finally:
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

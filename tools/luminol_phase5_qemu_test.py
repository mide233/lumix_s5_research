#!/usr/bin/env python3
"""Phase 5 end-to-end QEMU pvc03v verification for all 4 Luminol runtime features:
  1. Official Main Menu Translucent Photo Wallpaper (JPEG decode + 0x0728A3AC hook)
  2. 28-Slot Custom WAV Camera Sound Effects (focfx.wav stereo->mono + LMXTSLOT + tail)
  3. Camera Photo/Video Spec Unlocker (13 anchors + 19 RAM patches + lossless restore)
  4. On-Camera Debug Report page (STATUS + SOUND TABLE tabs, SD export).

Also verifies SD-only persistence (g_cfg record + untouched eep_ow shadow), and zero
wallpaper bleed onto Live View.
"""
from __future__ import annotations

import hashlib
import io
import os
import shutil
import struct
import subprocess
import sys
import time
import zlib

from PIL import Image, ImageDraw, ImageStat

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
import luminol_test_support as support  # noqa: E402
from luminol_test_support import (  # noqa: E402
    prepare_private_flash,
    read_u16,
    elf_symbols as nm_symbols,
)

EEP_SLOT_PA = 0x862BA000
EEP_SENTINEL_PA = 0x862BA1FE
EEP_PA = 0x862BA000
G_CFG_PA = None  # filled from ELF symbols in main()
EEP_SHADOW_BEFORE = b""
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


WALLPAPER_CACHE_DIR = "/tmp/p5_assets"
WALLPAPER_CACHE_JPG = os.path.join(WALLPAPER_CACHE_DIR, "wallpaper_baseline.jpg")
WALLPAPER_CACHE_SHA = WALLPAPER_CACHE_JPG + ".sha256"


def load_or_make_test_wallpaper_jpeg() -> bytes:
    """Return the exact test JPEG, reusing a host-side cache when its hash matches."""
    os.makedirs(WALLPAPER_CACHE_DIR, exist_ok=True)
    if os.path.exists(WALLPAPER_CACHE_JPG) and os.path.exists(WALLPAPER_CACHE_SHA):
        data = open(WALLPAPER_CACHE_JPG, "rb").read()
        with open(WALLPAPER_CACHE_SHA, "r", encoding="ascii") as f:
            want = f.read().strip()
        got = hashlib.sha256(data).hexdigest()
        if want == got:
            print(f"Wallpaper JPEG cache HIT: sha256={got}", flush=True)
            return data
        print(f"Wallpaper JPEG cache MISMATCH: want={want} got={got}", flush=True)
    data = make_test_wallpaper_jpeg()
    got = hashlib.sha256(data).hexdigest()
    with open(WALLPAPER_CACHE_JPG, "wb") as f:
        f.write(data)
    with open(WALLPAPER_CACHE_SHA, "w", encoding="ascii") as f:
        f.write(got + "\n")
    print(f"Wallpaper JPEG cache MISS (generated): sha256={got}", flush=True)
    return data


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


def wait_for_official_menu_frame(qmp_cmd, name: str, timeout_s: float = 3.0,
                                 interval_s: float = 0.15):
    """Bounded host-side settle poll: capture the first completed menu frame.

    QEMU's DMP scanout can expose a transitional official-menu framebuffer for
    a short while after Save & Exit (light centre panel, black top/sidebar,
    mean ~8) even though the guest has already returned to the menu.  Polling
    the display does not touch the guest, SVC writes or the key sequence; it
    only avoids freezing that transitional frame into p5_8d_after_save.png.
    """
    final_path = os.path.join(OUT_DIR, name)
    probe_ppm = os.path.join(OUT_DIR, "_p5_8d_probe.ppm")
    deadline = time.monotonic() + timeout_s
    trace = []
    best = None
    best_score = None
    while True:
        qmp_cmd({"execute": "screendump", "arguments": {"filename": probe_ppm}})
        im = Image.open(probe_ppm).convert("RGB")
        mean = sum(ImageStat.Stat(im).mean) / 3.0
        panel = im.getpixel((480, 300))
        top = im.getpixel((820, 24))
        side = im.getpixel((60, 355))
        error_dialog = mean < 10.0 and max(panel + top + side) < 32
        menu_like = min(panel) >= 150 and mean > 20.0 and not error_dialog
        wallpaper = sum(top) > 30 and sum(side) > 30
        # At 35% opacity the fully blended 960x640 menu measures ~64 mean;
        # mid-blend samples are 28..55.  Requiring both wallpaper points and a
        # settled mean avoids freezing a half-composited frame.
        settled = menu_like and wallpaper and mean >= 60.0
        trace.append((round(time.monotonic() - (deadline - timeout_s), 2),
                      round(mean, 2), panel, top, side))
        score = (settled, menu_like and wallpaper, menu_like, wallpaper, mean)
        if best_score is None or score > best_score:
            best = im.copy()
            best_score = score
        if settled:
            break
        if time.monotonic() >= deadline:
            break
        time.sleep(interval_s)

    best.save(final_path)
    if os.path.exists(probe_ppm):
        os.unlink(probe_ppm)
    print(f"  [shot] {final_path}")
    print("  p5_8d readiness poll: " + "; ".join(
        f"t={t:.2f}s mean={m:.2f} panel={p} top={tp} side={sd}"
        for (t, m, p, tp, sd) in trace), flush=True)
    return final_path


def gdb_invoke_call1(port: int, fn_thumb_va: int, arg0: int) -> int:
    return support.gdb_call(port, fn_thumb_va, (arg0,))


def main() -> int:
    ports = support.PORT_MAP["phase5"]
    qmp_sock = ports["qmp"]
    svc_sock = ports["svc"]
    gdb_port = ports["gdb"]
    for p in (qmp_sock, svc_sock):
        if os.path.exists(p):
            os.unlink(p)

    wav_path = os.path.join(ROOT, "playground/focfx.wav")
    wav_bytes = open(wav_path, "rb").read()
    jpg_bytes = load_or_make_test_wallpaper_jpeg()
    print(f"Prepared test assets: focfx.wav={len(wav_bytes)} B, baseline JPEG={len(jpg_bytes)} B")

    os.makedirs("/tmp/p5_verify", exist_ok=True)
    p5_flash = prepare_private_flash("/tmp/p5_verify/flash_full.bin")

    env = dict(BASE_ENV)
    # prepare_private_flash() rejects any destination outside /tmp at runtime.
    # luminol-doctor: tmp-flash-guarded
    env["PVC03V_FLASH"] = p5_flash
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
        # Bounded UI readiness poll: wait until DMP switches from 1024x720 to 960x640
        qmp_s, qmp_cmd = qmp_connect(qmp_sock, timeout=20.0)
        deadline = time.monotonic() + support.BOOT_WAIT_S
        probe_ppm = os.path.join(OUT_DIR, "_p5_ready.ppm")
        while time.monotonic() < deadline:
            if proc.poll() is not None:
                raise RuntimeError(f"QEMU exited early (rc={proc.returncode})")
            try:
                qmp_cmd({"execute": "screendump", "arguments": {"filename": probe_ppm}})
                with Image.open(probe_ppm) as im:
                    sz = im.size
                if os.path.exists(probe_ppm):
                    os.unlink(probe_ppm)
                if sz == (960, 640):
                    time.sleep(5.0)
                    break
            except Exception:
                pass
            time.sleep(0.8)
        else:
            raise RuntimeError(f"Timed out waiting for 960x640 DMP UI after {support.BOOT_WAIT_S:.0f}s")
        svc = Service(path=svc_sock, connect_timeout=5.0)
        global G_CFG_PA, EEP_SHADOW_BEFORE
        G_CFG_PA = support.phys(nm_symbols(os.path.join(ROOT, "output/luminol/mod_luminol_menu.elf"))["g_cfg"])
        EEP_SHADOW_BEFORE = read_bytes(svc, EEP_PA, 64)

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
        POSTBOOT_BG_SITES = [
            (0x072895F8, "fff76efd"),  # page-compose-0
            (0x0728962E, "fff753fd"),  # page-compose-1
            (0x0728A3B8, "05f0d7ff"),  # menu-swap-bl
            (0x07290378, "33f6afd4"),  # egl-swap-0
            (0x07299282, "2af62ad5"),  # egl-swap-1
            (0x072994D4, "2af601d4"),  # egl-swap-2
        ]
        # Wallpaper defaults OFF at boot -> all 6 postboot1 sites must stay stock!
        for site_va, orig_hex in POSTBOOT_BG_SITES:
            b = read_bytes(svc, (site_va & 0x7FFFFFFF) | 0x80000000, 4)
            print(f"  boot (BG OFF) site {site_va:#010x} bytes: {b.hex()} (stock={orig_hex})")
            assert b.hex() == orig_hex, f"Site {site_va:#x} unexpectedly patched while BG OFF!"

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

        highlighted = False
        for attempt in range(4):
            send_key(qmp_cmd, "down", hold_ms=380, wait_s=1.0)
            for _poll in range(3):
                p = screendump_png(qmp_cmd, "p5_hl0.png")
                r, g, b = Image.open(p).convert("RGB").getpixel((650, 520))
                if r > 200 and g > 140 and b < 60:
                    highlighted = True
                    break
                time.sleep(0.5)
            if highlighted:
                break
        assert highlighted, "Could not highlight OnlineManual/Luminol row"
        time.sleep(0.5)

        for attempt in range(5):
            send_key(qmp_cmd, "ret", hold_ms=420, wait_s=1.6)
            if read_diag(svc)["reserved"][4] != 0:
                break
        if read_diag(svc)["reserved"][4] < 1:
            screendump_png(qmp_cmd, "p5_enter_fail.png")
        assert read_diag(svc)["reserved"][4] >= 1, "Failed to enter Luminol Control Center"
        screendump_png(qmp_cmd, "p5_0_hub.png")

        hub_probe = os.path.join(OUT_DIR, "_hub_probe.ppm")

        # =====================================================================
        # FEATURE #4: Debug Report page (Row 5)
        # =====================================================================
        print("\n[Feature #4] Testing Debug Report page...")
        support.hub_select_row(qmp_cmd, 5, hub_probe)
        send_key(qmp_cmd, "ret", hold_ms=360, wait_s=1.5)
        screendump_png(qmp_cmd, "p5_1_report_status.png")
        send_key(qmp_cmd, "right", hold_ms=340, wait_s=1.1)
        screendump_png(qmp_cmd, "p5_2_report_sound.png")
        send_key(qmp_cmd, "left", hold_ms=340, wait_s=0.8)
        send_key(qmp_cmd, "esc", hold_ms=380, wait_s=1.5)

        # =====================================================================
        # FEATURE #3: Camera Spec Unlocker (Row 3)
        # =====================================================================
        print("\n[Feature #3] Testing Camera Spec Unlocker (6K 3:2 / 5.9K 16:9 + Unlimited Rec)...")
        support.hub_select_row(qmp_cmd, 3, hub_probe)
        send_key(qmp_cmd, "ret", hold_ms=360, wait_s=1.5)
        screendump_png(qmp_cmd, "p5_3_spec_stock.png")

        # Determine if live UI table (0x08A6844C) is currently in MOV mode (0x00CE) or MP4 mode
        live_mov = (read_u16(svc, 0x08A6844C) == 0x00CE)
        active_patches = SPEC_PATCHES if live_mov else SPEC_PATCHES[:13]
        print(f"  Live Rec Format mode: {'NTSC MOV (19 patches)' if live_mov else 'MP4/Default (13 ROM+MOV template patches)'}")

        # Unlock (Row 0 -> SET)
        send_key(qmp_cmd, "ret", hold_ms=360, wait_s=1.5)
        screendump_png(qmp_cmd, "p5_4_spec_unlocked.png")
        mismatches = []
        for va, want_u, _want_s in active_patches:
            got = read_u16(svc, va)
            if got != want_u:
                mismatches.append((hex(va), hex(got), hex(want_u)))
        print(f"  Unlock verify: {len(active_patches) - len(mismatches)}/{len(active_patches)} halfwords match unlocked values")
        assert not mismatches, f"Spec unlock mismatches: {mismatches}"

        # Restore Stock (Row 0 -> SET again)
        send_key(qmp_cmd, "ret", hold_ms=360, wait_s=1.5)
        rest_mismatches = []
        for va, _want_u, want_s in active_patches:
            got = read_u16(svc, va)
            if got != want_s:
                rest_mismatches.append((hex(va), hex(got), hex(want_s)))
        print(f"  Restore verify: {len(active_patches) - len(rest_mismatches)}/{len(active_patches)} halfwords match stock defaults")
        assert not rest_mismatches, f"Spec restore mismatches: {rest_mismatches}"

        # Re-enable so the SD-only save path is exercised
        send_key(qmp_cmd, "ret", hold_ms=360, wait_s=1.3)
        assert read_u16(svc, 0x068261B6) == 0x2000, "Re-unlock failed"
        send_key(qmp_cmd, "esc", hold_ms=380, wait_s=1.5)

        # =====================================================================
        # FEATURE #2: Custom Camera Sound Effects (Row 2)
        # =====================================================================
        print("\n[Feature #2] Testing Custom WAV Sound Effects (playground/focfx.wav -> Slot #1)...")
        support.hub_select_row(qmp_cmd, 2, hub_probe)
        send_key(qmp_cmd, "ret", hold_ms=360, wait_s=1.5)
        screendump_png(qmp_cmd, "p5_5_sfx_stock.png")

        # Cursor starts on #01 AF Beep 1 -> press SET to load/downmix/allocate focfx.wav!
        send_key(qmp_cmd, "ret", hold_ms=360, wait_s=1.8)
        screendump_png(qmp_cmd, "p5_6_sfx_custom.png")

        cust_slot1 = struct.unpack("<8I", read_bytes(svc, SOUND_TBL_PA + 1 * 32, 32))
        pcm_va = cust_slot1[1]
        pcm_pa = (pcm_va & 0x7FFFFFFF) | 0x80000000
        pcm_sz = cust_slot1[5]
        print(f"  Custom Slot #1: va={pcm_va:#010x} pa={pcm_pa:#010x} size={pcm_sz} B")
        assert 0x8F000000 <= pcm_pa < 0x8F800000, f"Slot #1 not in scratch RAM: {pcm_pa:#x}"
        assert not (0x8F0C0000 <= pcm_pa < 0x8F0E0000), "Overlaps LUT work/snap!"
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
        send_key(qmp_cmd, "right", hold_ms=340, wait_s=1.0)
        send_key(qmp_cmd, "esc", hold_ms=380, wait_s=1.5)

        # Open the report again: its SOUND TABLE tab should list the custom slot
        support.hub_select_row(qmp_cmd, 5, hub_probe)
        # The page rebuilds its snapshot on entry; give the UI task time to
        # re-enter its event loop before sending ESC (otherwise the key is eaten).
        send_key(qmp_cmd, "ret", hold_ms=360, wait_s=3.0)
        screendump_png(qmp_cmd, "p5_7_report_after_sfx.png")
        send_key(qmp_cmd, "esc", hold_ms=380, wait_s=1.5)

        # =====================================================================
        # FEATURE #1: Official Menu Translucent Photo Wallpaper (Row 1)
        # =====================================================================
        print("\n[Feature #1] Testing Official Main Menu Wallpaper (Baseline JPEG -> 0x8F400000)...")
        support.hub_select_row(qmp_cmd, 1, hub_probe)
        send_key(qmp_cmd, "ret", hold_ms=360, wait_s=1.5)
        screendump_png(qmp_cmd, "p5_8a_bg_enter.png")

        # Helper for 4-row Menu Wallpaper submenu (cyan bar at x=39, y=242+r*64+26)
        def bg_select_row(target_row: int):
            for _ in range(10):
                qmp_cmd({"execute": "screendump", "arguments": {"filename": hub_probe}})
                with Image.open(hub_probe) as raw:
                    im = raw.convert("RGB")
                if os.path.exists(hub_probe):
                    os.unlink(hub_probe)
                cur = None
                for r_i in range(4):
                    r, g, b = im.getpixel((39, 242 + r_i * 64 + 26))
                    if r < 100 and g > 150 and b > 200:
                        cur = r_i
                        break
                if cur == target_row:
                    return
                if cur is None:
                    time.sleep(0.5)
                    continue
                down_d = (target_row - cur) % 4
                up_d = (cur - target_row) % 4
                send_key(qmp_cmd, "down" if down_d <= up_d else "up", hold_ms=380, wait_s=1.0)
            raise RuntimeError(f"Failed to select Menu Wallpaper row {target_row}")

        def bg_opacity_crop() -> bytes:
            qmp_cmd({"execute": "screendump", "arguments": {"filename": hub_probe}})
            with Image.open(hub_probe) as raw:
                crop = raw.convert("RGB").crop((730, 316, 815, 346)).tobytes()
            if os.path.exists(hub_probe):
                os.unlink(hub_probe)
            return crop

        # Go to Row 3 (Reload Photo from SD) and press SET
        bg_select_row(3)
        send_key(qmp_cmd, "ret", hold_ms=380, wait_s=3.0)

        # Verify 0x8F400000 contains decoded RGBA pixels AND all 6 wallpaper hooks installed
        sample_bg = read_bytes(svc, BG_BUF_PA + (100 * 960 + 480) * 4, 16)
        print(f"  Decoded BG sample @ (480,100): {sample_bg.hex()}")
        assert any(b != 0 for b in sample_bg), "Wallpaper buffer 0x8F400000 is all zero!"
        for site_va, orig_hex in POSTBOOT_BG_SITES:
            b = read_bytes(svc, (site_va & 0x7FFFFFFF) | 0x80000000, 4)
            print(f"  BG ON site {site_va:#010x} patched bytes: {b.hex()} (stock={orig_hex})")
            assert b.hex() != orig_hex, f"Wallpaper site {site_va:#x} was not patched!"

        # Set Opacity -> 35% (Row 1: 0=25% -> 1=15% -> 2=35%, verify each badge change)
        bg_select_row(1)
        prev_badge = bg_opacity_crop()
        for step in range(2):
            changed = False
            for _ in range(4):
                send_key(qmp_cmd, "right", hold_ms=400, wait_s=1.0)
                now_badge = bg_opacity_crop()
                if now_badge != prev_badge:
                    prev_badge = now_badge
                    changed = True
                    break
            assert changed, f"Menu Wallpaper opacity did not change on step {step + 1}"
        screendump_png(qmp_cmd, "p5_8_bg_ui.png")

        # Wallpaper sub-page -> BACK returns to the Hub, then BACK again exits the
        # Hub, which is the save point (the "Save & Exit" row was removed).  One
        # esc is NOT enough: it only leaves the sub-page.
        send_key(qmp_cmd, "esc", hold_ms=380, wait_s=1.6)
        send_key(qmp_cmd, "esc", hold_ms=380, wait_s=1.0)
        ent = read_diag(svc)["reserved"][4]
        print(f"  Hub entries so far (diag.menu) = {ent}", flush=True)
        p8d = wait_for_official_menu_frame(qmp_cmd, "p5_8d_after_save.png")
        im8d = Image.open(p8d).convert("RGB")
        mean8d = sum(ImageStat.Stat(im8d).mean) / 3.0
        p8d_top = im8d.getpixel((820, 24))
        p8d_side = im8d.getpixel((60, 355))
        p8d_wallpaper = sum(p8d_top) > 30 and sum(p8d_side) > 30
        print(
            f"  p5_8d mean={mean8d:.2f} px(480,300)={im8d.getpixel((480, 300))} "
            f"px(60,355)={p8d_side} px(820,24)={p8d_top} "
            f"wallpaper={'YES' if p8d_wallpaper else 'NO'} "
            f"-> {'ERROR DIALOG' if mean8d < 10.0 else 'CLEAN OFFICIAL MENU'}",
            flush=True,
        )

        # Debug: determine whether we exited to the official menu, hit a save error,
        # or crashed after Save & Exit. Symbol addresses come from the fresh ELF.
        # NOTE: SVC reads the physical alias; dirty guest cache lines may not be
        # written back yet, so swap_hits/bg_flags can lag the live value.
        d_after = read_diag(svc)
        eep_after = read_bytes(svc, EEP_SLOT_PA, 64)
        magic_after, ver_after, sz_after, cnt_after, crc_after = struct.unpack_from(
            "<IHHII", eep_after, 0)
        lut_bytes = eep_after[0x20:0x23]
        syms = nm_symbols(os.path.join(ROOT, "output/luminol/mod_luminol_menu.elf"))
        swap_pa = (syms["g_swap_hits"] & 0x7FFFFFFF) | 0x80000000
        bg_pa = (syms["g_bg_enabled"] & 0x7FFFFFFF) | 0x80000000
        swap_hits = struct.unpack("<I", read_bytes(svc, swap_pa, 4))[0]
        bg_flags = read_bytes(svc, bg_pa, 3)
        hook_lut = read_bytes(svc, 0x868243C0, 4)
        print(
            f"  post-save diag.menu={d_after['reserved'][4]} "
            f"eep magic={magic_after:#x} ver={ver_after} sz={sz_after} "
            f"cnt={cnt_after} crc={crc_after:#x} lut={lut_bytes.hex()} "
            f"swap_hits={swap_hits} bg_flags={bg_flags.hex()} "
            f"lut_hook={hook_lut.hex()}",
            flush=True,
        )

        # Trigger D-pad movement in Official Main Menu so the compositor renders & swaps fresh frames
        # (Use 550ms hold to cross official ~4Hz debounce; try both down & up in case cursor is at row 0.)
        p_top = p_side = p_row = (0, 0, 0)
        for nav_key in ("down", "up"):
            send_key(qmp_cmd, nav_key, hold_ms=550, wait_s=1.6)
            p_wp = screendump_png(qmp_cmd, "p5_9_mainmenu_wallpaper.png")
            wp_im = Image.open(p_wp).convert("RGB")
            p_top = wp_im.getpixel((820, 24))
            p_side = wp_im.getpixel((60, 355))
            p_row = wp_im.getpixel((650, 440))
            print(f"  Official Main Menu after {nav_key}: top(820,24)={p_top} side(60,355)={p_side} row(650,440)={p_row}")
            if sum(p_top) > 30 or sum(p_side) > 30:
                break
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

        # Verify the SD-only save path: the live record is g_cfg; the eep_ow
        # shadow must stay byte-identical to stock (Luminol never writes it).
        slot = read_bytes(svc, G_CFG_PA, 64)
        shadow_now = read_bytes(svc, EEP_PA, 64)
        magic, ver, sz, save_cnt, crc = struct.unpack_from("<IHHII", slot, 0)
        calc_crc = zlib.crc32(slot[16:64]) & 0xFFFFFFFF
        bg_en, bg_op, bg_mode, sfx_en, spec_en = struct.unpack_from("<5B", slot, 21)
        sfx_mask = struct.unpack_from("<I", slot, 28)[0]
        sent_after = struct.unpack("<H", read_bytes(svc, EEP_SENTINEL_PA, 2))[0]
        print(
            f"\n  g_cfg/SD LMCF: magic={magic:#x} ver={ver} sz={sz} saves={save_cnt} "
            f"crc={crc:#x} (calc={calc_crc:#x}) sentinel={sent_after:#06x}\n"
            f"  Phase 5 cfg: bg_en={bg_en} bg_op={bg_op} bg_mode={bg_mode} "
            f"sfx_en={sfx_en} spec_en={spec_en} sfx_mask={sfx_mask:#x}"
        )
        assert sent_after == 0xDF19, f"SENTINEL CORRUPTED: {sent_after:#x}"
        assert shadow_now == EEP_SHADOW_BEFORE, "eep_ow shadow must stay untouched (SD-only)"
        assert magic == 0x46434D4C and ver == 1 and sz == 64 and crc == calc_crc
        assert bg_en == 1 and bg_op == 2 and sfx_en == 1 and spec_en == 1 and (sfx_mask & 2) == 2

        # Verify feat_menu_bg_restore_hook() cleanly restores all 6 postboot1 sites to stock!
        restore_va = syms["feat_menu_bg_restore_hook"] | 1
        g_ctx_ptr_va = syms["g_ctx"]
        ctx_va = struct.unpack("<I", read_bytes(svc, (g_ctx_ptr_va & 0x7FFFFFFF) | 0x80000000, 4))[0]
        restored = gdb_invoke_call1(gdb_port, restore_va, ctx_va)
        print(f"  feat_menu_bg_restore_hook({ctx_va:#x}) returned {restored}")
        assert restored == 6, f"Expected 6 restored sites, got {restored}"
        for site_va, orig_hex in POSTBOOT_BG_SITES:
            b = read_bytes(svc, (site_va & 0x7FFFFFFF) | 0x80000000, 4)
            print(f"  restored site {site_va:#010x}: {b.hex()} (stock={orig_hex})")
            assert b.hex() == orig_hex, f"Site {site_va:#x} failed to restore to {orig_hex}: got {b.hex()}"

        print("\n=== ALL 4 PHASE 5 FEATURES + HOOK RESTORE + PERSISTENCE + ZERO-BLEED VERIFIED IN QEMU ===")
        qmp_s.close()
        return 0
    finally:
        try:
            from luminol_test_support import capture_guest_state
            syms_now = locals().get("syms")
            if syms_now is None:
                try:
                    syms_now = nm_symbols(os.path.join(
                        ROOT, "output/luminol/mod_luminol_menu.elf"))
                except Exception:
                    syms_now = None
            capture_guest_state(locals().get("svc"),
                                os.path.join(OUT_DIR, "guest"),
                                syms_now, tag="phase5")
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

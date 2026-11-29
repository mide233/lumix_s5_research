#!/usr/bin/env python3
"""Shared, stdlib-only helpers for Luminol QEMU test forensics.

Used by the test runner and by the tests themselves (in their ``finally``
block) to snapshot the guest state *before* QEMU is terminated.  It must not
raise: a failure while collecting evidence must never mask the real test
failure.
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import struct
import subprocess
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASELINE_FLASH = os.path.join(ROOT, "output/qemu/flash_full.bin")

EEP_PA = 0x862BA000
EEP_SENTINEL_PA = 0x862BA1FE
DIAG_PA = 0x8F300000

# Central port/socket map for every QEMU entry point.  Keep this in sync with
# the scripts; the runner prints the selected entries and `make doctor` still
# source-scans explicit PVC03V_FLASH overrides.
#   qmp/svc: Unix socket path (``<run-dir>`` is chosen per run)
#   gdb:     TCP port, or None when the entry point has no GDB stub
PORT_MAP = {
    "phase2": {
        "qmp": "/tmp/s5_lum_c.qmp",
        "svc": "/tmp/s5_lum_c.svc",
        "gdb": 12345,
    },
    "menu": {
        "qmp": "/tmp/s5_lmn_menu.qmp",
        "svc": "/tmp/s5_lmn_menu.svc",
        "gdb": 12369,
    },
    "phase5": {
        "qmp": "/tmp/s5_p5.qmp",
        "svc": "/tmp/s5_p5.svc",
        "gdb": 12379,
    },
    "phase6": {
        "qmp": "/tmp/p6_lut_verify/qmp.sock",
        "svc": "/tmp/p6_lut_verify/svc.sock",
        "gdb": 12381,
    },
    "minimal-p6": {
        "qmp": "<run-dir>/qmp.sock",
        "svc": "<run-dir>/svc.sock",
        "gdb": 12397,
    },
    "minimal-p5": {
        "qmp": "<run-dir>/qmp.sock",
        "svc": "<run-dir>/svc.sock",
        "gdb": 12398,
    },
    "s5_qemu_run": {
        "qmp": "/tmp/s5_<tag>.qmp",
        "svc": "/tmp/s5_<tag>.svc (with --svc)",
        "gdb": None,
    },
    "s5_svc_selftest": {
        "qmp": "/tmp/s5_m2.qmp",
        "svc": "/tmp/s5_m2.svc",
        "gdb": None,
    },
    "run_gdb": {
        "qmp": "/tmp/s5_gdbx.qmp",
        "svc": None,
        "gdb": 1234,
    },
}


def _truthy(value) -> bool:
    return str(value).strip().lower() in ("1", "true", "yes", "on")


def assert_private_flash(env_or_path=None):
    """Refuse writable QEMU runs against the shared baseline flash image.

    ``env_or_path`` may be an environment mapping, a path, or None (read
    ``os.environ``).  When ``PVC03V_FLASH_ALLOW_WRITE=1`` the target must not
    resolve to ``output/qemu/flash_full.bin``; a missing target is treated as
    the baseline because that is the QEMU default.  Read-only runs are never
    rejected, and any path under /tmp is always accepted.
    """
    if env_or_path is None or hasattr(env_or_path, "get"):
        env = os.environ if env_or_path is None else env_or_path
        target = env.get("PVC03V_FLASH")
        allow = env.get("PVC03V_FLASH_ALLOW_WRITE")
    else:
        target = os.fspath(env_or_path)
        allow = os.environ.get("PVC03V_FLASH_ALLOW_WRITE")
    if not _truthy(allow):
        return
    baseline = os.path.realpath(BASELINE_FLASH)
    resolved = (os.path.realpath(os.path.expanduser(os.fspath(target)))
                if target else baseline)
    if resolved == baseline:
        raise RuntimeError(
            "refusing PVC03V_FLASH_ALLOW_WRITE=1 against shared baseline %s; "
            "use a fresh private copy under /tmp (prepare_private_flash)"
            % BASELINE_FLASH)


def prepare_private_flash(dest, source=None):
    """Create a fresh, writable private flash copy under /tmp.

    Canonical tests must not inherit EEP/NAND state from a previous run, and
    must never write the baseline image in output/qemu.  Copy through a
    temporary file + os.replace so a failed copy cannot leave a truncated
    image behind.  This is the F10 fix: unconditional fresh copy, not
    ``if not exists``.
    """
    if source is None:
        source = BASELINE_FLASH
    dest = os.path.abspath(dest)
    assert_private_flash(dest)
    if not dest.startswith("/tmp/"):
        raise ValueError("private flash must live under /tmp: %s" % dest)
    if not os.path.isfile(source):
        raise FileNotFoundError(source)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    tmp = dest + ".tmp"
    try:
        os.unlink(tmp)
    except FileNotFoundError:
        pass
    shutil.copyfile(source, tmp)
    os.replace(tmp, dest)
    print("[flash] fresh private copy %s <- %s (%d B)" %
          (dest, source, os.path.getsize(dest)), flush=True)
    return dest

# Luminol-specific runtime hook sites (VA, length, label).
HOOK_READS = (
    (0x068243C0, 4, "lut_cdu_hook"),
    (0x066AE770, 2, "lut_playback_fix"),
    (0x068A35A6, 10, "menu_enter_hook"),
    (0x0646F8DC, 4, "stub_mount_hook_1"),
    (0x0646FE98, 4, "stub_mount_hook_2"),
)

# Stock instruction anchors used to prove the official image is untouched.
PROGRAM_BASE = 0x06280000
POSTBOOT1_BASE = 0x07267000
PROGRAM_ANCHORS = (
    ("version-1", 0x063181E2, "90029002"),
    ("version-2", 0x063B0000, "90029002"),
    ("mount-hook-1", 0x0646F8DC, "64f16dfb"),
    ("mount-hook-2", 0x0646FE98, "64f18ff8"),
    ("plan-b", 0x068C70A4, "99f86800"),
    ("menu-enter", 0x068A35A6, "70b50e46"),
    ("lut-cdu", 0x068243C0, "2de9f043"),
    ("lut-play", 0x066AE770, "13d0"),
)
POSTBOOT1_ANCHORS = (
    ("page-compose-0", 0x072895F8, "fff76efd"),
    ("page-compose-1", 0x0728962E, "fff753fd"),
    ("menu-swap-bl", 0x0728A3B8, "05f0d7ff"),
    ("egl-swap-0", 0x07290378, "33f6afd4"),
    ("egl-swap-1", 0x07299282, "2af62ad5"),
    ("egl-swap-2", 0x072994D4, "2af601d4"),
)


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def elf_symbols(elf: str) -> dict:
    """Best-effort ``{name: value}`` symbol map from arm-none-eabi-nm/nm.

    Returns ``{}`` instead of raising when the toolchain or ELF is missing;
    callers use it only for optional guest-state enrichment.
    """
    for tool in ("arm-none-eabi-nm", "nm"):
        path = shutil.which(tool)
        if not path:
            continue
        try:
            p = subprocess.run([path, elf], capture_output=True, text=True,
                               timeout=30, errors="replace")
        except (OSError, subprocess.TimeoutExpired):
            continue
        if p.returncode != 0:
            continue
        syms = {}
        for line in p.stdout.splitlines():
            parts = line.split()
            if len(parts) >= 3:
                try:
                    syms[parts[2]] = int(parts[0], 16)
                except ValueError:
                    pass
        if syms:
            return syms
    return {}


def sym_value(symbols, name):
    if not symbols or name not in symbols:
        return None
    v = symbols[name]
    return v[0] if isinstance(v, tuple) else v


def phys(va: int) -> int:
    return (va & 0x7FFFFFFF) | 0x80000000


def _read(svc, pa: int, n: int):
    from s5svc_qemu import read_bytes
    return read_bytes(svc, pa, n)


def _write(path: str, data: bytes):
    with open(path, "wb") as f:
        f.write(data)


def capture_guest_state(svc, out_dir, symbols=None, tag: str = "") -> dict:
    """Snapshot EEP/diag/cfg/hooks/telemetry to ``out_dir``.

    Never raises.  Returns a JSON-serialisable dict for the failure bundle.
    """
    state = {"tag": tag, "errors": [], "files": {}}
    if svc is None:
        state["errors"].append("no live service handle (failure before boot/SVC)")
        return state
    try:
        os.makedirs(out_dir, exist_ok=True)
    except OSError as exc:
        state["errors"].append(f"cannot create {out_dir}: {exc}")
        return state

    def grab(name, pa, n):
        try:
            data = _read(svc, pa, n)
            path = os.path.join(out_dir, name)
            _write(path, data)
            state["files"][name] = path
            return data
        except Exception as exc:
            state["errors"].append(f"{name} @0x{pa:08x}: {exc}")
            return None

    eep = grab("eep_64.bin", EEP_PA, 64)
    grab("eep_sentinel_2.bin", EEP_SENTINEL_PA, 2)
    grab("diag_96.bin", DIAG_PA, 96)

    if eep is not None and len(eep) == 64:
        magic, ver, size, saves, crc = struct.unpack_from("<IHHII", eep, 0)
        calc = zlib.crc32(eep[16:64]) & 0xFFFFFFFF
        state["eep"] = {
            "magic": f"0x{magic:08x}",
            "version": ver,
            "size": size,
            "save_count": saves,
            "crc": f"0x{crc:08x}",
            "calc": f"0x{calc:08x}",
            "crc_ok": crc == calc,
            "hex": eep.hex(),
        }

    g_cfg = sym_value(symbols, "g_cfg")
    if g_cfg is not None:
        cfg = grab("cfg_64.bin", phys(g_cfg), 64)
        if cfg is not None:
            state["cfg_hex"] = cfg.hex()

    g_ctx = sym_value(symbols, "g_ctx")
    if g_ctx is not None:
        raw = grab("g_ctx_4.bin", phys(g_ctx), 4)
        if raw is not None:
            ctx = struct.unpack("<I", raw)[0]
            state["g_ctx"] = f"0x{ctx:08x}"
            try:
                ctx_raw = _read(svc, phys(ctx), 8)
                api_ver, body_ver, drive = struct.unpack_from("<IHH", ctx_raw, 0)
                state["ctx"] = {
                    "api_ver": api_ver,
                    "body_ver": f"0x{body_ver:04x}",
                    "drive": f"0x{drive:04x}",
                }
            except Exception as exc:
                state["errors"].append(f"ctx @0x{ctx:08x}: {exc}")

    hooks = {}
    for va, n, label in HOOK_READS:
        try:
            raw = _read(svc, phys(va), n)
            hooks[label] = {"va": f"0x{va:08x}", "hex": raw.hex()}
        except Exception as exc:
            state["errors"].append(f"{label} @0x{va:08x}: {exc}")
    if hooks:
        state["hooks"] = hooks

    for name in ("g_swap_hits", "g_swap_calls", "g_bg_enabled", "g_bg_ready",
                 "g_bg_suspended", "g_bg_opacity_idx", "g_bg_mode",
                 "g_lut_enabled", "g_lut_mode", "g_hook_installed"):
        va = sym_value(symbols, name)
        if va is None:
            continue
        try:
            raw = _read(svc, phys(va), 4)
            state.setdefault("symbols", {})[name] = {
                "va": f"0x{va:08x}",
                "u32": f"0x{struct.unpack('<I', raw)[0]:08x}",
                "bytes": raw.hex(),
            }
        except Exception as exc:
            state["errors"].append(f"{name} @0x{va:08x}: {exc}")

    path = os.path.join(out_dir, "guest_state.json")
    try:
        with open(path, "w", encoding="utf-8") as f:
            json.dump(state, f, indent=2, sort_keys=True)
        state["files"]["guest_state.json"] = path
    except OSError as exc:
        state["errors"].append(f"guest_state.json: {exc}")
    return state


def _read_va(path: str, base: int, va: int, size: int):
    if not os.path.isfile(path):
        return None
    off = va - base
    if off < 0:
        return None
    with open(path, "rb") as f:
        f.seek(off)
        data = f.read(size)
    return data if len(data) == size else None


def encode_thumb2_bl(src_va: int, dst_va: int) -> bytes:
    rel = dst_va - (src_va + 4)
    s = (rel >> 24) & 1
    i1 = (rel >> 23) & 1
    i2 = (rel >> 22) & 1
    j1 = ((~i1) ^ s) & 1
    j2 = ((~i2) ^ s) & 1
    hw1 = 0xF000 | (s << 10) | ((rel >> 12) & 0x3FF)
    hw2 = 0xD000 | (j1 << 13) | (j2 << 11) | ((rel >> 1) & 0x7FF)
    return struct.pack("<HH", hw1, hw2)


def hook_sites_snapshot() -> dict:
    """Compare stock program/postboot1 anchors and Luminol image patches."""
    stock = os.path.join(ROOT, "output/decrypted/program.bin")
    lum = os.path.join(ROOT, "output/luminol/program_v20_luminol.bin")
    post = os.path.join(ROOT, "output/decrypted/postboot1.bin")
    out = {"program_stock": stock, "program_luminol": lum, "postboot1": post,
           "anchors": [], "luminol_patches": []}
    for label, va, want_hex in PROGRAM_ANCHORS:
        got = _read_va(stock, PROGRAM_BASE, va, len(want_hex) // 2)
        out["anchors"].append({
            "image": "program.bin", "label": label, "va": f"0x{va:08x}",
            "want": want_hex, "got": got.hex() if got else None,
            "ok": got is not None and got.hex() == want_hex,
        })
    for label, va, want_hex in POSTBOOT1_ANCHORS:
        got = _read_va(post, POSTBOOT1_BASE, va, len(want_hex) // 2)
        out["anchors"].append({
            "image": "postboot1.bin", "label": label, "va": f"0x{va:08x}",
            "want": want_hex, "got": got.hex() if got else None,
            "ok": got is not None and got.hex() == want_hex,
        })
    for va, label in ((0x063181E2, "version-1"), (0x063B0000, "version-2")):
        got = _read_va(lum, PROGRAM_BASE, va, 4)
        out["luminol_patches"].append({
            "label": label, "va": f"0x{va:08x}", "want": "00020002",
            "got": got.hex() if got else None,
            "ok": got is not None and got.hex() == "00020002",
        })
    for va, label in ((0x0646F8DC, "mount-1"), (0x0646FE98, "mount-2")):
        want = encode_thumb2_bl(va, 0x06351000).hex()
        got = _read_va(lum, PROGRAM_BASE, va, 4)
        out["luminol_patches"].append({
            "label": label, "va": f"0x{va:08x}", "want": want,
            "got": got.hex() if got else None,
            "ok": got is not None and got.hex() == want,
        })
    return out


def image_stats(path: str) -> dict:
    """Mean / unique colours / key pixels for a screenshot (PIL optional)."""
    try:
        from PIL import Image, ImageStat
    except Exception as exc:
        return {"error": f"PIL unavailable: {exc}"}
    try:
        im = Image.open(path).convert("RGB")
        w, h = im.size
        mean = [round(v, 2) for v in ImageStat.Stat(im).mean]
        colors = im.getcolors(maxcolors=w * h + 1)
        key = {}
        for x, y in ((480, 300), (60, 355), (820, 24), (650, 520),
                     (650, 440), (480, 320), (120, 600)):
            if 0 <= x < w and 0 <= y < h:
                key[f"{x},{y}"] = list(im.getpixel((x, y)))
        return {
            "path": path,
            "size": [w, h],
            "mean": mean,
            "mean_all": round(sum(mean) / 3.0, 2),
            "unique_colors": len(colors) if colors is not None else None,
            "key_pixels": key,
        }
    except Exception as exc:
        return {"path": path, "error": repr(exc)}

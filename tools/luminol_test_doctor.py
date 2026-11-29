#!/usr/bin/env python3
"""Luminol test doctor: fast, risk-oriented preflight for S5 mod development.

This is the cheap gate that runs *before* any 22 s QEMU boot.  It never
boots QEMU and never writes into the workspace; it only inspects build
artifacts, source anchors and git state.

Design goal: catch the class of mistakes that otherwise costs hours of
blind QEMU debugging (wrong flash, stale ELF symbol, BSS crossing the
firmware overlay, accidentally patched official hook site, unregistered
scratch buffer, dirty temporary script).

Checks (PASS / SKIP / FAIL):
  artifacts   module ELF + LUMINOL.BIN + Luminol/stock program pair
  container   LMNL header, CRC32, payload/BSS vs ELF, entry offset
  bss         __bss_end < 0x06380000 (margin printed)
  redline     load_addr + payload + BSS stays below the overlay
  cfg         g_cfg symbol size == 64
  scratch     fixed buffers are registered, inside the 8 MiB pool, no overlap
  hooks       stock original instruction anchors unchanged; Luminol image
              carries the expected mount/version patches
  qemu        qemu/pvc03v.c byte-identical to the vendored copy
  flash       every explicit PVC03V_FLASH override in test scripts is /tmp
  assets      required fixtures exist, with SHA-256 recorded
  hygiene     no tools/_p*_tmp.py, sensitive files untracked/unstaged
  docs        active-doc links resolve, no orphan notes, START_HERE facts fresh
  env         arm-none-eabi toolchain + qemu-system-arm present

Exit status is non-zero only when at least one check FAILs.  SKIP means the
check could not be evaluated (for example the gitignored QEMU source tree is
absent); it is reported but does not fail the gate.
"""
from __future__ import annotations

import argparse
import filecmp
import glob
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import luminol_test_support as support  # noqa: E402

MOD_ELF = "output/luminol/mod_luminol_menu.elf"
LUMINOL_BIN = "output/luminol/LUMINOL.BIN"
PROGRAM_LUM = "output/luminol/program_v20_luminol.bin"
PROGRAM_STOCK = "output/decrypted/program.bin"
POSTBOOT1 = "output/decrypted/postboot1.bin"
QEMU_BIN = "tools_re/qemu-build/qemu-system-arm"
PVC03V_SRC = "qemu/pvc03v.c"
PVC03V_VENDORED = "tools_re/qemu-8.2.2/hw/arm/pvc03v.c"

BSS_LIMIT = support.BSS_LIMIT
SCRATCH_START = support.SCRATCH_START
SCRATCH_END = support.SCRATCH_END
WIN0 = support.WIN0
WIN1 = support.WIN1

TEST_SCRIPTS = (
    "tools/luminol_test_support.py",
    "tools/luminol_qemu_test.py",
    "tools/luminol_menu_qemu_test.py",
    "tools/luminol_phase5_qemu_test.py",
    "tools/luminol_phase6_lut_qemu_test.py",
    "tools/luminol_minimal_repro.py",
    "tools/luminol_commit_lite_qemu_test.py",
)

ASSETS = (
    ("assets.focfx_wav", "playground/focfx.wav", "Phase 5 SFX fixture"),
    ("assets.lut_cinewarm", "playground/Lumix_Tool/luts/CINEWARM.cube",
     "Phase 6 CINEWARM fixture"),
    ("assets.lut_bw_hc", "playground/Lumix_Tool/luts/BW_HC.cube",
     "Phase 6 BW_HC fixture"),
    ("assets.loader1", "output/decrypted/loader1.bin", "official chain loader1"),
    ("assets.flash_full", "output/qemu/flash_full.bin", "132 MiB NAND image"),
    ("assets.ui_baseline", "output/qemu/ui_normal_boot.png",
     "Phase 2 Gate A baseline"),
    ("assets.osd_baseline", "output/qemu/osd_final_planeA.bin",
     "Phase 2 Gate B baseline"),
)

PROGRAM_ANCHORS = support.PROGRAM_ANCHORS
POSTBOOT1_BASE = support.POSTBOOT1_BASE
POSTBOOT1_ANCHORS = support.POSTBOOT1_ANCHORS

_TOOL_CACHE = {}


class Result:
    def __init__(self, name: str, status: str, detail: str):
        self.name = name
        self.status = status
        self.detail = detail


def _find_tool(name: str):
    if name in _TOOL_CACHE:
        return _TOOL_CACHE[name]
    candidates = [name]
    if name in ("gcc", "nm", "readelf", "objcopy", "size"):
        candidates.insert(0, "arm-none-eabi-" + name)
    path = None
    for cand in candidates:
        path = shutil.which(cand)
        if path:
            break
    _TOOL_CACHE[name] = path
    return path


def _run(cmd, timeout=30):
    return subprocess.run(
        cmd, cwd=ROOT, capture_output=True, text=True, timeout=timeout,
        errors="replace",
    )


def _rel(path: str) -> str:
    return os.path.relpath(path, ROOT)


def _sha256(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _file_check(name: str, relpath: str, label: str):
    path = os.path.join(ROOT, relpath)
    if not os.path.isfile(path):
        return Result(name, "FAIL", f"missing: {relpath} ({label})")
    size = os.path.getsize(path)
    if size == 0:
        return Result(name, "FAIL", f"empty: {relpath} ({label})")
    return Result(
        name, "PASS",
        f"{relpath} ({size:,} B, sha256={_sha256(path)[:16]}…, {label})",
    )


# ---------------------------------------------------------------------------
# ELF / container
# ---------------------------------------------------------------------------

def _load_symbols(elf: str):
    """Return ({name: (value, size|None)}, source) or (None, error)."""
    nm = _find_tool("nm")
    if nm:
        try:
            p = _run([nm, "-nS", elf])
        except (OSError, subprocess.TimeoutExpired):
            p = None
        if p is not None and p.returncode == 0:
            syms = {}
            pat = re.compile(
                r"^\s*([0-9a-fA-F]+)\s+(?:([0-9a-fA-F]+)\s+)?([A-Za-z])\s+(\S+)\s*$"
            )
            for line in p.stdout.splitlines():
                m = pat.match(line)
                if m:
                    size = int(m.group(2), 16) if m.group(2) else None
                    syms[m.group(4)] = (int(m.group(1), 16), size)
            if syms:
                return syms, os.path.basename(nm)
    readelf = _find_tool("readelf")
    if readelf:
        try:
            p = _run([readelf, "-sW", elf])
        except (OSError, subprocess.TimeoutExpired):
            p = None
        if p is not None and p.returncode == 0:
            syms = {}
            pat = re.compile(
                r"^\s*\d+:\s+([0-9a-fA-F]+)\s+(\d+)\s+\S+\s+\S+\s+\S+\s+\S+\s+(\S+)\s*$"
            )
            for line in p.stdout.splitlines():
                m = pat.match(line)
                if m:
                    syms[m.group(3)] = (int(m.group(1), 16), int(m.group(2)))
            if syms:
                return syms, "readelf"
    return None, "nm/readelf unavailable or ELF unreadable"


def _elf_sections(elf: str):
    size_tool = _find_tool("size")
    if not size_tool:
        return None
    try:
        p = _run([size_tool, "-A", elf])
    except (OSError, subprocess.TimeoutExpired):
        return None
    if p.returncode != 0:
        return None
    secs = {}
    for line in p.stdout.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[0].startswith("."):
            try:
                secs[parts[0]] = (int(parts[1], 0), int(parts[2], 0))
            except ValueError:
                continue
    return secs


def _addr_allowed(addr: int, total: int):
    end = addr + total
    return (WIN0[0] <= addr and end <= WIN0[1]) or (
        WIN1[0] <= addr and end <= WIN1[1]
    )


def check_container(symbols):
    path = os.path.join(ROOT, LUMINOL_BIN)
    elf = os.path.join(ROOT, MOD_ELF)
    if not os.path.isfile(path):
        return Result("container.lmnl", "SKIP", f"{LUMINOL_BIN} is absent")
    raw = open(path, "rb").read()
    if len(raw) < 64:
        return Result("container.lmnl", "FAIL", f"{LUMINOL_BIN} shorter than 64 B")
    fmt = "<IHHHHIIIII32s"
    try:
        (magic, hdr_ver, flags, min_ver, max_ver, load_addr, entry_off,
         payload_sz, bss_sz, crc, name_b) = struct.unpack_from(fmt, raw, 0)
    except struct.error as exc:
        return Result("container.lmnl", "FAIL", f"header parse failed: {exc}")
    payload = raw[64:64 + payload_sz]
    calc_crc = zlib.crc32(payload) & 0xFFFFFFFF
    name = name_b.split(b"\x00", 1)[0].decode("ascii", "replace")
    problems = []
    if magic != 0x4C4E4D4C or hdr_ver != 1:
        problems.append(f"magic/ver=0x{magic:08x}/v{hdr_ver}")
    if len(payload) != payload_sz:
        problems.append(f"payload truncated {len(payload)}/{payload_sz}")
    if calc_crc != crc:
        problems.append(f"CRC 0x{crc:08x} != calc 0x{calc_crc:08x}")
    if not _addr_allowed(load_addr, payload_sz + bss_sz):
        problems.append(
            f"load 0x{load_addr:08x}+0x{payload_sz + bss_sz:x} outside WIN0/WIN1"
        )
    if entry_off >= payload_sz:
        problems.append(f"entry_off=0x{entry_off:x} >= payload")
    if not (min_ver <= 0x0200 <= max_ver):
        problems.append(f"body range {min_ver:#04x}..{max_ver:#04x} excludes 0x0200")

    secs = _elf_sections(elf) if os.path.isfile(elf) else None
    if secs:
        text = secs.get(".text")
        data = secs.get(".data")
        bss = secs.get(".bss")
        if text and text[1] != load_addr:
            problems.append(f"ELF .text=0x{text[1]:08x} != hdr load=0x{load_addr:08x}")
        if bss and bss[0] != bss_sz:
            problems.append(f"ELF .bss={bss[0]} != hdr bss={bss_sz}")
        if text and data:
            expect_payload = data[1] + data[0] - text[1]
            if expect_payload != payload_sz:
                # objcopy may include alignment padding; report only if larger.
                if expect_payload > payload_sz:
                    problems.append(
                        f"ELF text+data=0x{expect_payload:x} > payload 0x{payload_sz:x}"
                    )
    if problems:
        return Result("container.lmnl", "FAIL", "; ".join(problems))
    return Result(
        "container.lmnl", "PASS",
        f"name={name!r} load=0x{load_addr:08x} payload={payload_sz:,} B "
        f"bss={bss_sz:,} B CRC=0x{crc:08x}",
    )


def check_bss(symbols, sym_error):
    if symbols is None:
        return Result("bss.margin", "SKIP", f"symbol table unavailable: {sym_error}")
    if "__bss_end" not in symbols:
        return Result("bss.margin", "FAIL", "__bss_end not found in ELF")
    end = symbols["__bss_end"][0]
    margin = BSS_LIMIT - end
    if end >= BSS_LIMIT:
        return Result(
            "bss.margin", "FAIL",
            f"__bss_end=0x{end:08x} >= 0x{BSS_LIMIT:08x} "
            f"(over by {-margin:,} B)",
        )
    return Result(
        "bss.margin", "PASS",
        f"__bss_end=0x{end:08x} < 0x{BSS_LIMIT:08x}, "
        f"margin={margin:,} B ({margin / 1024.0:.1f} KiB)",
    )


def check_redline():
    path = os.path.join(ROOT, LUMINOL_BIN)
    if not os.path.isfile(path):
        return Result("load.redline", "SKIP", f"{LUMINOL_BIN} is absent")
    raw = open(path, "rb").read(64)
    if len(raw) < 64:
        return Result("load.redline", "SKIP", "short LMNL header")
    _, _, _, _, _, load_addr, _, payload_sz, bss_sz, _, _ = struct.unpack(
        "<IHHHHIIIII32s", raw
    )
    end = load_addr + payload_sz + bss_sz
    if WIN0[0] <= load_addr < WIN0[1]:
        margin = BSS_LIMIT - end
        if end >= BSS_LIMIT:
            return Result(
                "load.redline", "FAIL",
                f"load 0x{load_addr:08x}+0x{payload_sz + bss_sz:x} = "
                f"0x{end:08x} crosses 0x{BSS_LIMIT:08x} "
                f"(over by {-margin:,} B)",
            )
        return Result(
            "load.redline", "PASS",
            f"WIN0 end=0x{end:08x} < 0x{BSS_LIMIT:08x}, "
            f"margin={margin:,} B",
        )
    if WIN1[0] <= load_addr < WIN1[1]:
        return Result(
            "load.redline", "PASS",
            f"WIN1 load=0x{load_addr:08x} end=0x{end:08x} (outside 0x06380000 overlay)",
        )
    return Result("load.redline", "FAIL", f"load_addr=0x{load_addr:08x} outside windows")


def check_cfg_size(symbols, sym_error):
    if symbols is None:
        return Result("cfg.size", "SKIP", f"symbol table unavailable: {sym_error}")
    if "g_cfg" not in symbols:
        return Result("cfg.size", "SKIP", "g_cfg not present in this ELF")
    value, size = symbols["g_cfg"]
    if size is None:
        return Result(
            "cfg.size", "FAIL",
            f"g_cfg at 0x{value:08x} but size unavailable (need nm -S/readelf)",
        )
    if size != 64:
        return Result(
            "cfg.size", "FAIL",
            f"g_cfg size={size} B, expected 64 B (LMCF v1 layout)",
        )
    return Result("cfg.size", "PASS", f"g_cfg size=64 B at 0x{value:08x}")


# ---------------------------------------------------------------------------
# Scratch registry (ui_gfx.c / ui_gfx.h / feat_lut.c)
# ---------------------------------------------------------------------------

def _parse_defines(path: str):
    out = {}
    if not os.path.isfile(path):
        return out
    pat = re.compile(r"^\s*#define\s+([A-Za-z_]\w*)\s+(0x[0-9a-fA-F]+|\d+)u?\b")
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            m = pat.match(line)
            if m:
                out[m.group(1)] = int(m.group(2), 0)
    return out


def _scratch_value(token: str, defines):
    token = token.strip().rstrip("u")
    if token in defines:
        return defines[token]
    m = re.match(r"^(0x[0-9a-fA-F]+|\d+)$", token)
    return int(m.group(1), 0) if m else None


def check_scratch():
    header = os.path.join(ROOT, "luminol/mod/ui_gfx.h")
    source = os.path.join(ROOT, "luminol/mod/ui_gfx.c")
    lut = os.path.join(ROOT, "luminol/mod/feat_lut.c")
    if not (os.path.isfile(header) and os.path.isfile(source)):
        return Result("scratch.registry", "SKIP", "ui_gfx.h/ui_gfx.c not found")

    defines = _parse_defines(header)
    if defines.get("SCRATCH_PHYS_START") != SCRATCH_START or \
            defines.get("SCRATCH_PHYS_END") != SCRATCH_END:
        return Result(
            "scratch.registry", "FAIL",
            "SCRATCH_PHYS_START/END do not match the 0x8F000000..0x8F800000 pool",
        )

    text = open(source, "r", encoding="utf-8", errors="replace").read()
    block = re.search(r"k_lmn_regions\[\]\s*=\s*\{(.*?)\};", text, re.S)
    if not block:
        return Result("scratch.registry", "FAIL", "k_lmn_regions[] not found")
    ranges = []
    pat = re.compile(
        r"\{\s*([A-Za-z_]\w*|0x[0-9a-fA-F]+u?)\s*,\s*"
        r"([A-Za-z_]\w*|0x[0-9a-fA-F]+u?)\s*\}"
    )
    for m in pat.finditer(block.group(1)):
        a = _scratch_value(m.group(1), defines)
        b = _scratch_value(m.group(2), defines)
        if a is None or b is None:
            return Result(
                "scratch.registry", "FAIL",
                f"cannot resolve registry range {m.group(1)}..{m.group(2)}",
            )
        ranges.append((a, b))

    problems = []
    for a, b in ranges:
        if not (SCRATCH_START <= a < b <= SCRATCH_END):
            problems.append(f"range 0x{a:08x}..0x{b:08x} outside 8 MiB pool")
    ordered = sorted(ranges)
    for (a0, b0), (a1, b1) in zip(ordered, ordered[1:]):
        if a1 < b0:
            problems.append(
                f"overlap 0x{a0:08x}..0x{b0:08x} and 0x{a1:08x}..0x{b1:08x}"
            )

    # Fixed buffers declared outside .bss must be covered by a registry entry.
    lut_defs = _parse_defines(lut)
    fixed = []
    for macro, size, label in (
        ("LUT_WORK_PA", 0x1000, "LUT work table"),
        ("LUT_SNAP_PA", 0x1000, "LUT slot snapshots"),
        ("LUT_TELEM_VA", 0x40, "LUT telemetry mirror"),
        ("QEMU_STAGE_VA", 0x40, "QEMU staging descriptor"),
    ):
        addr = lut_defs.get(macro)
        if addr is None:
            problems.append(f"{macro} not found in feat_lut.c")
            continue
        phys = (addr & 0x7FFFFFFF) | 0x80000000 if addr < 0x80000000 else addr
        if 0x0F000000 <= addr < 0x0F200000:
            phys = (addr & 0x7FFFFFFF) | 0x80000000
        fixed.append((phys, phys + size, label))

    for a, b, label in fixed:
        if not any(ra <= a and b <= rb for ra, rb in ranges):
            problems.append(f"{label} 0x{a:08x}..0x{b:08x} is not registered")

    if problems:
        return Result("scratch.registry", "FAIL", "; ".join(problems))
    return Result(
        "scratch.registry", "PASS",
        f"{len(ranges)} registered ranges, no overlap, fixed buffers covered "
        f"(pool={SCRATCH_START:#x}..{SCRATCH_END:#x})",
    )


# ---------------------------------------------------------------------------
# Hook anchors
# ---------------------------------------------------------------------------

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


def _encode_thumb2_bl(src_va: int, dst_va: int) -> bytes:
    rel = dst_va - (src_va + 4)
    s = (rel >> 24) & 1
    i1 = (rel >> 23) & 1
    i2 = (rel >> 22) & 1
    j1 = ((~i1) ^ s) & 1
    j2 = ((~i2) ^ s) & 1
    hw1 = 0xF000 | (s << 10) | ((rel >> 12) & 0x3FF)
    hw2 = 0xD000 | (j1 << 13) | (j2 << 11) | ((rel >> 1) & 0x7FF)
    return struct.pack("<HH", hw1, hw2)


def check_hooks():
    stock = os.path.join(ROOT, PROGRAM_STOCK)
    lum = os.path.join(ROOT, PROGRAM_LUM)
    post = os.path.join(ROOT, POSTBOOT1)
    if not os.path.isfile(stock):
        return Result("hooks.anchors", "SKIP", f"missing {PROGRAM_STOCK}")
    problems = []
    for label, va, want_hex in PROGRAM_ANCHORS:
        got = _read_va(stock, 0x06280000, va, len(want_hex) // 2)
        want = bytes.fromhex(want_hex)
        if got is None:
            problems.append(f"{label}@{va:#x}: unreadable")
        elif got != want:
            problems.append(
                f"{label}@{va:#x}: got {got.hex()} want {want_hex}"
            )
    if os.path.isfile(post):
        for label, va, want_hex in POSTBOOT1_ANCHORS:
            got = _read_va(post, POSTBOOT1_BASE, va, len(want_hex) // 2)
            want = bytes.fromhex(want_hex)
            if got is None:
                problems.append(f"{label}@{va:#x}: unreadable")
            elif got != want:
                problems.append(
                    f"{label}@{va:#x}: got {got.hex()} want {want_hex}"
                )
        post_note = "postboot1 anchors checked"
    else:
        post_note = "postboot1.bin absent (program anchors only)"

    # The 56 KiB stub cave must still be erased 0xFF in the stock image.
    cave = _read_va(stock, 0x06280000, 0x06351000, 0x1000)
    if cave is None or cave != b"\xFF" * 0x1000:
        problems.append("stock 0x06351000..0x06352000 is not an all-0xFF cave")

    # Luminol image: version + mount hooks must be intentionally patched;
    # runtime hook sites must still be stock.
    if os.path.isfile(lum):
        for va, label in ((0x063181E2, "lum version-1"),
                          (0x063B0000, "lum version-2")):
            got = _read_va(lum, 0x06280000, va, 4)
            if got != bytes.fromhex("00020002"):
                problems.append(f"{label}: got {got.hex() if got else 'unreadable'}")
        for va, label in ((0x0646F8DC, "lum mount-1"),
                          (0x0646FE98, "lum mount-2")):
            got = _read_va(lum, 0x06280000, va, 4)
            want = _encode_thumb2_bl(va, 0x06351000)
            if got != want:
                problems.append(
                    f"{label}: got {got.hex() if got else 'unreadable'} "
                    f"want {want.hex()}"
                )
        planb = _read_va(lum, 0x06280000, 0x068C70A4, 4)
        if planb not in (bytes.fromhex("99f86800"), bytes.fromhex("f8e700bf")):
            problems.append(f"lum plan-b site: unexpected {planb.hex() if planb else 'unreadable'}")
        for va, label in ((0x068A35A6, "lum menu-enter"),
                          (0x068243C0, "lum lut-cdu"),
                          (0x066AE770, "lum lut-play")):
            want = dict((v, w) for _, v, w in PROGRAM_ANCHORS)[va]
            got = _read_va(lum, 0x06280000, va, len(want) // 2)
            if got != bytes.fromhex(want):
                problems.append(
                    f"{label} must stay stock, got "
                    f"{got.hex() if got else 'unreadable'}"
                )
    else:
        problems.append(f"{PROGRAM_LUM} missing")

    if problems:
        return Result("hooks.anchors", "FAIL", "; ".join(problems[:6]))
    return Result(
        "hooks.anchors", "PASS",
        f"{len(PROGRAM_ANCHORS)} program anchors stock; {post_note}; "
        "Luminol image patches intentional",
    )


# ---------------------------------------------------------------------------
# QEMU source sync
# ---------------------------------------------------------------------------

def check_qemu_sync():
    src = os.path.join(ROOT, PVC03V_SRC)
    dst = os.path.join(ROOT, PVC03V_VENDORED)
    if not os.path.isfile(src):
        return Result("qemu.pvc03v_sync", "FAIL", f"missing {PVC03V_SRC}")
    if not os.path.isfile(dst):
        return Result(
            "qemu.pvc03v_sync", "SKIP",
            f"{PVC03V_VENDORED} absent (run ./qemu/build_qemu.sh)",
        )
    cmp = shutil.which("cmp")
    try:
        if cmp:
            p = _run([cmp, "-s", src, dst])
            same = p.returncode == 0
        else:
            same = filecmp.cmp(src, dst, shallow=False)
    except (OSError, subprocess.TimeoutExpired) as exc:
        return Result("qemu.pvc03v_sync", "FAIL", f"comparison failed: {exc!r}")
    if same:
        return Result("qemu.pvc03v_sync", "PASS", "pvc03v.c copies are byte-identical")
    return Result(
        "qemu.pvc03v_sync", "FAIL",
        "qemu/pvc03v.c differs from tools_re/qemu-8.2.2/hw/arm/pvc03v.c",
    )


# ---------------------------------------------------------------------------
# Private flash source scan
# ---------------------------------------------------------------------------

def _strip_comment(text: str) -> str:
    return re.sub(r"\s+#.*$", "", text).strip()


def _script_paths(script: str):
    try:
        with open(script, "r", encoding="utf-8", errors="replace") as f:
            lines = f.readlines()
    except OSError as exc:
        return None, f"cannot read {_rel(script)}: {exc}"

    values = {"ROOT": ROOT}
    joins = {}
    assign = re.compile(r"^\s*([A-Za-z_]\w*)\s*=\s*(.+?)\s*$")
    quoted = re.compile(r"""^["']([^"']+)["']$""")
    joined = re.compile(
        r"""^os\.path\.join\(\s*([A-Za-z_]\w*)\s*,\s*["']([^"']+)["']\s*\)$"""
    )
    for line in lines:
        m = assign.match(line)
        if not m:
            continue
        name, rhs = m.group(1), _strip_comment(m.group(2))
        q = quoted.match(rhs)
        if q:
            values[name] = q.group(1)
            continue
        j = joined.match(rhs)
        if j:
            joins[name] = (j.group(1), j.group(2))

    def resolve(name: str, depth: int = 0):
        if depth > 12:
            return None
        if name in values and isinstance(values[name], str):
            return values[name]
        if name in joins:
            base, leaf = joins[name]
            base_val = resolve(base, depth + 1)
            if base_val is not None:
                return os.path.normpath(os.path.join(base_val, leaf))
        return None

    return (lines, resolve), None


def _resolve_expr(expr: str, resolve):
    expr = _strip_comment(expr)
    q = re.match(r"""^["']([^"']+)["']$""", expr)
    if q:
        return q.group(1)
    var = re.match(r"^([A-Za-z_]\w*)$", expr)
    if var:
        return resolve(var.group(1))
    j = re.match(
        r"""^os\.path\.join\(\s*([A-Za-z_]\w*)\s*,\s*["']([^"']+)["']\s*\)$""",
        expr,
    )
    if j:
        base = resolve(j.group(1))
        if base is not None:
            return os.path.normpath(os.path.join(base, j.group(2)))
    return None


def check_flash_tmp():
    flash_re = re.compile(r"""["']PVC03V_FLASH["']\s*[\]:]\s*[:=]?\s*(.+?)\s*$""")
    allow_re = re.compile(r"""["']PVC03V_FLASH_ALLOW_WRITE["']\s*[\]:]\s*[:=]?\s*(.+?)\s*$""")

    notes = []
    failures = []
    checked = 0
    for rel in TEST_SCRIPTS:
        path = os.path.join(ROOT, rel)
        if not os.path.isfile(path):
            continue
        parsed, err = _script_paths(path)
        if err:
            failures.append(err)
            continue
        lines, resolve = parsed
        checked += 1
        overrides = []
        allow_write = False
        runtime_guarded = False
        for i, line in enumerate(lines):
            if line.lstrip().startswith("#"):
                continue
            m = flash_re.search(line)
            if m:
                expr = m.group(1)
                resolved = _resolve_expr(expr, resolve)
                if resolved is None:
                    window = "".join(lines[max(0, i - 6):i + 1])
                    if "luminol-doctor: tmp-flash-guarded" in window:
                        runtime_guarded = True
                        notes.append(f"{_rel(path)}: runtime-guarded /tmp flash")
                    else:
                        failures.append(
                            f"{_rel(path)}: cannot statically resolve "
                            f"PVC03V_FLASH={expr} (add a /tmp assert or "
                            "`luminol-doctor: tmp-flash-guarded` marker)"
                        )
                else:
                    overrides.append(resolved)
            a = allow_re.search(line)
            if a:
                val = _strip_comment(a.group(1)).strip("\"'")
                if val not in ("0", "false", "False", "None", ""):
                    allow_write = True

        for resolved in overrides:
            abs_path = os.path.abspath(resolved)
            if not (abs_path == "/tmp" or abs_path.startswith("/tmp/")):
                failures.append(
                    f"{_rel(path)}: PVC03V_FLASH={resolved} is not under /tmp"
                )
        if allow_write and not (overrides or runtime_guarded):
            failures.append(
                f"{_rel(path)}: PVC03V_FLASH_ALLOW_WRITE enabled without a "
                "private /tmp PVC03V_FLASH override"
            )
        notes.append(
            f"{os.path.basename(rel)}="
            f"{'/tmp override' if overrides else ('runtime-guarded' if runtime_guarded else 'read-only inherit')}"
        )

    if failures:
        return Result("tests.flash_tmp", "FAIL", "; ".join(failures))
    if checked == 0:
        return Result("tests.flash_tmp", "SKIP", "no test scripts found")
    return Result(
        "tests.flash_tmp", "PASS",
        f"{checked} scripts checked; explicit flash is /tmp-only "
        f"({', '.join(notes)})",
    )


# ---------------------------------------------------------------------------
# Programs / assets / hygiene
# ---------------------------------------------------------------------------

def check_program_pair():
    lum = os.path.join(ROOT, PROGRAM_LUM)
    stock = os.path.join(ROOT, PROGRAM_STOCK)
    if not os.path.isfile(lum):
        return Result("artifacts.program_luminol", "FAIL", f"missing: {PROGRAM_LUM}")
    if not os.path.isfile(stock):
        return Result(
            "artifacts.program_luminol", "FAIL",
            f"missing stock baseline: {PROGRAM_STOCK}",
        )
    lum_sz = os.path.getsize(lum)
    stock_sz = os.path.getsize(stock)
    if lum_sz != stock_sz:
        return Result(
            "artifacts.program_luminol", "FAIL",
            f"{PROGRAM_LUM}={lum_sz:,} B but {PROGRAM_STOCK}={stock_sz:,} B "
            "(red-zone comparison requires equal length)",
        )
    return Result(
        "artifacts.program_luminol", "PASS",
        f"{PROGRAM_LUM} ({lum_sz:,} B, same length as stock)",
    )


def _git_status(relpath: str):
    git = shutil.which("git")
    if not git:
        return None, "git not found"
    try:
        p = _run([git, "status", "--porcelain=v1", "--", relpath])
    except (OSError, subprocess.TimeoutExpired) as exc:
        return None, repr(exc)
    if p.returncode != 0:
        return None, p.stderr.strip() or f"git status rc={p.returncode}"
    return p.stdout.rstrip("\n"), None


def _git_tracked(relpath: str) -> bool:
    git = shutil.which("git")
    if not git:
        return False
    try:
        p = _run([git, "ls-files", "--error-unmatch", "--", relpath])
    except (OSError, subprocess.TimeoutExpired):
        return False
    return p.returncode == 0


def check_untracked_note():
    rel = "notes/QEMU_PHASE5_READONLY.md"
    if not os.path.exists(os.path.join(ROOT, rel)):
        return Result("notes.phase5_readonly", "SKIP", f"{rel} is absent")
    status, err = _git_status(rel)
    if status is None:
        return Result("notes.phase5_readonly", "SKIP", f"cannot query git: {err}")
    if status.startswith("??") or status.startswith("!!"):
        return Result(
            "notes.phase5_readonly", "PASS",
            f"untracked and not staged ({status.strip()})",
        )
    if status == "":
        if _git_tracked(rel):
            return Result(
                "notes.phase5_readonly", "FAIL",
                f"{rel} is tracked; it must stay untracked",
            )
        return Result("notes.phase5_readonly", "PASS", "not tracked and not staged")
    return Result(
        "notes.phase5_readonly", "FAIL",
        f"unexpected git state: {status.strip()} (must be untracked/unstaged)",
    )


def check_opencode_unstaged():
    rel = "opencode.json"
    if not os.path.exists(os.path.join(ROOT, rel)):
        return Result("opencode.unstaged", "PASS", f"{rel} absent (not staged)")
    status, err = _git_status(rel)
    if status is None:
        return Result("opencode.unstaged", "SKIP", f"cannot query git: {err}")
    if status == "" or status.startswith("??") or status.startswith("!!"):
        return Result(
            "opencode.unstaged", "PASS",
            f"not staged ({status.strip() or 'clean/ignored'})",
        )
    index = status[0]
    if index in ("A", "M", "R", "C", "D"):
        return Result(
            "opencode.unstaged", "FAIL",
            f"index contains staged changes: {status.strip()}",
        )
    return Result(
        "opencode.unstaged", "PASS",
        f"worktree-only change, not staged ({status.strip()})",
    )


def check_ports_unique():
    seen_gdb = {}
    seen_sock = {}
    dups = []
    for name, entry in support.PORT_MAP.items():
        gdb = entry.get("gdb")
        if gdb is not None:
            if gdb in seen_gdb:
                dups.append(f"gdb:{gdb} ({seen_gdb[gdb]} vs {name})")
            seen_gdb[gdb] = name
        for kind in ("qmp", "svc"):
            sock = entry.get(kind)
            if sock and "<" not in sock:
                if sock in seen_sock:
                    dups.append(f"{kind}:{sock} ({seen_sock[sock]} vs {name})")
                seen_sock[sock] = name
    if dups:
        return Result("ports.unique", "FAIL", "collisions in PORT_MAP: " + "; ".join(dups))
    return Result(
        "ports.unique", "PASS",
        f"{len(seen_gdb)} unique GDB ports, {len(seen_sock)} unique static sockets",
    )


def check_no_hardcoded_bss():
    # Flag hardcoded module .bss addresses in 0x86374000..0x863AFFFF inside test scripts.
    pat = re.compile(r"\b0x86(37[4-9A-Fa-f][0-9A-Fa-f]{3}|3[89Aa][0-9A-Fa-f]{4})\b")
    hits = []
    for rel in TEST_SCRIPTS:
        if rel.endswith("luminol_test_support.py"):
            continue
        path = os.path.join(ROOT, rel)
        if not os.path.isfile(path):
            continue
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            for lineno, line in enumerate(f, 1):
                code = line.split("#", 1)[0]
                for m in pat.finditer(code):
                    hits.append(f"{rel}:{lineno}={m.group(0)}")
    if hits:
        return Result(
            "tests.no_hardcoded_bss", "FAIL",
            "hardcoded module .bss addresses (use elf_symbols()): " + ", ".join(hits[:8]),
        )
    return Result(
        "tests.no_hardcoded_bss", "PASS",
        "no hardcoded module .bss addresses in test scripts",
    )


def check_linker_bss_assert():
    rel = "luminol/mod/luminol_mod.ld"
    path = os.path.join(ROOT, rel)
    if not os.path.isfile(path):
        return Result("linker.bss_assert", "FAIL", f"missing: {rel}")
    text = open(path, "r", encoding="utf-8", errors="replace").read()
    if re.search(r"ASSERT\s*\(\s*__bss_end\s*<=\s*0x06380000", text):
        return Result("linker.bss_assert", "PASS", f"{rel} enforces __bss_end <= 0x06380000")
    return Result(
        "linker.bss_assert", "FAIL",
        f"{rel} missing ASSERT(__bss_end <= 0x06380000, ...)",
    )


def check_no_legacy_commit():
    hits = []
    pat = re.compile(r"\b(FN_EEP_OW_COMMIT_SAVE|0x068324[Cc][AaBb])\b")
    for path in sorted(glob.glob(os.path.join(ROOT, "luminol/mod/*.c"))):
        text = open(path, "r", encoding="utf-8", errors="replace").read()
        # Strip C block and line comments before scanning code.
        code = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
        code = re.sub(r"//.*", "", code)
        if pat.search(code):
            hits.append(_rel(path))
    if hits:
        return Result(
            "persist.no_legacy_commit", "FAIL",
            "legacy 640 KiB commit 0x068324CB referenced in code: " + ", ".join(hits),
        )
    return Result(
        "persist.no_legacy_commit", "PASS",
        "luminol/mod/*.c makes zero calls to 640 KiB 0x068324CB (uses 512 B commit-lite)",
    )


def check_no_tmp_scripts():
    patterns = ("tools/_p5_*_tmp.py", "tools/_p6_*_tmp.py",
                "tools/_p[0-9]*_tmp.py")
    hits = set()
    for pattern in patterns:
        hits.update(glob.glob(os.path.join(ROOT, pattern)))
    if hits:
        return Result(
            "tree.no_tmp_scripts", "FAIL",
            "temporary scripts present: " + ", ".join(_rel(h) for h in sorted(hits)),
        )
    return Result(
        "tree.no_tmp_scripts", "PASS",
        "no tools/_p5_*_tmp.py or tools/_p6_*_tmp.py scripts",
    )


def check_docs_integrity():
    import check_docs  # tools/check_docs.py (same directory)
    status, detail = check_docs.run()
    return Result("docs.integrity", status, detail)


def check_toolchain():
    missing = []
    for tool in ("gcc", "objcopy", "nm", "readelf", "size"):
        if _find_tool(tool) is None:
            missing.append("arm-none-eabi-" + tool)
    if missing:
        return Result("toolchain.arm_none_eabi", "FAIL", "missing: " + ", ".join(missing))
    return Result(
        "toolchain.arm_none_eabi", "PASS",
        "arm-none-eabi-gcc/objcopy/nm/readelf/size available",
    )


def check_qemu_binary():
    path = os.path.join(ROOT, QEMU_BIN)
    if not os.path.isfile(path):
        return Result(
            "env.qemu_binary", "FAIL",
            f"missing: {QEMU_BIN} (run ./qemu/build_qemu.sh)",
        )
    if not os.access(path, os.X_OK):
        return Result("env.qemu_binary", "FAIL", f"not executable: {QEMU_BIN}")
    return Result("env.qemu_binary", "PASS", f"{QEMU_BIN} is executable")


def main() -> int:
    ap = argparse.ArgumentParser(description="Luminol static preflight gate")
    ap.add_argument("--json", action="store_true",
                    help="emit machine-readable JSON report to stdout")
    ap.add_argument("--quiet", "-q", action="store_true",
                    help="only print failures and summary line")
    args = ap.parse_args()

    results = []
    results.append(_file_check("artifacts.mod_elf", MOD_ELF, "linked module"))
    results.append(_file_check("artifacts.mod_hello",
                               "output/luminol/mod_hello.bin",
                               "Phase 2 Gate C fixture"))
    results.append(_file_check("artifacts.luminol_bin", LUMINOL_BIN, "SD container"))
    results.append(check_program_pair())

    symbols, sym_error = (None, f"ELF absent: {MOD_ELF}")
    if os.path.isfile(os.path.join(ROOT, MOD_ELF)):
        symbols, sym_error = _load_symbols(os.path.join(ROOT, MOD_ELF))
    results.append(check_container(symbols))
    results.append(check_bss(symbols, sym_error))
    results.append(check_redline())
    results.append(check_linker_bss_assert())
    results.append(check_cfg_size(symbols, sym_error))
    results.append(check_scratch())
    results.append(check_persist_and_hooks := check_no_legacy_commit())
    results.append(check_hooks())
    results.append(check_qemu_sync())
    results.append(check_ports_unique())
    results.append(check_flash_tmp())
    results.append(check_no_hardcoded_bss())
    for name, rel, label in ASSETS:
        results.append(_file_check(name, rel, label))
    results.append(check_no_tmp_scripts())
    results.append(check_untracked_note())
    results.append(check_opencode_unstaged())
    results.append(check_docs_integrity())
    results.append(check_toolchain())
    results.append(check_qemu_binary())
    _ = check_persist_and_hooks

    passed = sum(r.status == "PASS" for r in results)
    skipped = sum(r.status == "SKIP" for r in results)
    failed = sum(r.status == "FAIL" for r in results)

    if args.json:
        payload = {
            "workspace": ROOT,
            "ok": failed == 0,
            "summary": {"pass": passed, "skip": skipped, "fail": failed},
            "checks": [
                {"name": r.name, "status": r.status, "detail": r.detail}
                for r in results
            ],
        }
        print(json.dumps(payload, indent=2))
        return 1 if failed else 0

    width = max(len(r.name) for r in results)
    if not args.quiet:
        print(f"Luminol test doctor — workspace {ROOT}")
        print()
    for r in results:
        if args.quiet and r.status == "PASS":
            continue
        print(f"[{r.status}] {r.name:<{width}}  {r.detail}")
    if not args.quiet:
        print()
    print(f"Summary: {passed} PASS, {skipped} SKIP, {failed} FAIL")
    if failed:
        print("Doctor FAILED — do not start QEMU; fix the items above first.")
        return 1
    if not args.quiet:
        print("Doctor OK — preflight passed. Next: make repro (minimal) before test-canonical.")
    return 0


if __name__ == "__main__":
    sys.exit(main())

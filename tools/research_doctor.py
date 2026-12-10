#!/usr/bin/env python3
"""Fast static health check for the DC-S5 research repository (`make doctor`).

Verifies:
  1. qemu/pvc03v.c byte-for-byte parity with tools_re/qemu-8.2.2/hw/arm/pvc03v.c
     (and playground/Luminol/qemu/pvc03v.c when present).
  2. Built QEMU pvc03v binary availability (tools_re/qemu-build/qemu-system-arm).
  3. Presence of read-only official firmware, decrypted V2.90 partitions, and
     real-camera dumps under output/.
  4. Documentation link & index integrity via tools/check_docs.py.
  5. Git hygiene (no tracked large blobs / official_firmware / output leaks).

Usage:
    python3 tools/research_doctor.py
    python3 tools/research_doctor.py --json
"""
from __future__ import annotations

import argparse
import filecmp
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import check_docs  # noqa: E402


def run_checks() -> list[dict]:
    results: list[dict] = []

    def add(name: str, status: str, detail: str) -> None:
        results.append({"name": name, "status": status, "detail": detail})

    # 1. qemu/pvc03v.c parity with tools_re
    src_pvc = ROOT / "qemu" / "pvc03v.c"
    re_pvc = ROOT / "tools_re" / "qemu-8.2.2" / "hw" / "arm" / "pvc03v.c"
    if not src_pvc.is_file():
        add("qemu.pvc03v_src", "FAIL", "qemu/pvc03v.c missing")
    elif not re_pvc.is_file():
        add("qemu.pvc03v_parity", "SKIP", "tools_re/qemu-8.2.2 source tree not unpacked")
    elif filecmp.cmp(src_pvc, re_pvc, shallow=False):
        add("qemu.pvc03v_parity", "PASS", f"qemu/pvc03v.c == tools_re ({src_pvc.stat().st_size:,} B)")
    else:
        add("qemu.pvc03v_parity", "FAIL", "qemu/pvc03v.c differs from tools_re/qemu-8.2.2/hw/arm/pvc03v.c")

    # 2. Parity with official Luminol repo (if checked out under playground/Luminol)
    lum_pvc = ROOT / "playground" / "Luminol" / "qemu" / "pvc03v.c"
    if lum_pvc.is_file() and src_pvc.is_file():
        if filecmp.cmp(src_pvc, lum_pvc, shallow=False):
            add("qemu.luminol_parity", "PASS", "qemu/pvc03v.c == playground/Luminol/qemu/pvc03v.c")
        else:
            add("qemu.luminol_parity", "WARN", "qemu/pvc03v.c differs from playground/Luminol/qemu/pvc03v.c")
    else:
        add("qemu.luminol_parity", "SKIP", "playground/Luminol not checked out")

    # 3. QEMU binary
    qemu_bin = ROOT / "tools_re" / "qemu-build" / "qemu-system-arm"
    if qemu_bin.is_file() and os.access(qemu_bin, os.X_OK):
        add("qemu.binary", "PASS", str(qemu_bin.relative_to(ROOT)))
    elif shutil.which("qemu-system-arm"):
        add("qemu.binary", "WARN", f"custom pvc03v binary missing; PATH has {shutil.which('qemu-system-arm')}")
    else:
        add("qemu.binary", "WARN", "qemu-system-arm not built yet (run ./qemu/build_qemu.sh)")

    # 4. Read-only official firmware & decrypted partitions
    s5_upd = ROOT / "official_firmware" / "S5___V29.bin"
    dec_prog = ROOT / "output" / "decrypted" / "program.bin"
    if s5_upd.is_file() and dec_prog.is_file():
        add("assets.official_v29", "PASS", "official_firmware/S5___V29.bin + output/decrypted/program.bin present")
    else:
        add("assets.official_v29", "SKIP", "local gitignored official_firmware/ or output/decrypted/ not populated")

    # 5. Unique real-camera dumps & QEMU flash
    flash_full = ROOT / "output" / "qemu" / "flash_full.bin"
    ram_dump = ROOT / "output" / "s5_program_ram.bin"
    if flash_full.is_file() and ram_dump.is_file():
        add("assets.camera_dumps", "PASS", "output/qemu/flash_full.bin + real-HW RAM/flash dumps intact")
    else:
        add("assets.camera_dumps", "SKIP", "local gitignored output/qemu or camera dumps absent")

    # 6. Legacy prototype retired
    if (ROOT / "luminol").exists():
        add("repo.no_legacy_v1", "FAIL", "legacy luminol/ v1 prototype still present (official repo is playground/Luminol)")
    else:
        add("repo.no_legacy_v1", "PASS", "legacy monolithic luminol/ v1 prototype retired cleanly")

    # 7. Docs integrity
    d_status, d_detail = check_docs.run()
    add("docs.integrity", d_status, d_detail)

    # 8. Git tracked-files hygiene (never track official_firmware/, output/, playground/, or large tools_re/ trees)
    try:
        tracked = subprocess.check_output(
            [
                "git", "-C", str(ROOT), "ls-files",
                "official_firmware", "output", "playground",
                "tools_re/qemu-8.2.2", "tools_re/qemu-build", "tools_re/ghidra_install", "tools_re/jadx",
            ],
            text=True,
        ).strip()
        if tracked:
            add("git.hygiene", "FAIL", f"git tracks ignored asset(s): {tracked.splitlines()[0]}")
        else:
            add("git.hygiene", "PASS", "no ignored binary/external trees tracked")
    except (OSError, subprocess.SubprocessError) as exc:
        add("git.hygiene", "SKIP", f"git check unavailable: {exc}")

    return results


def main() -> int:
    ap = argparse.ArgumentParser(description="Static health check for lumix_s5_research")
    ap.add_argument("--json", action="store_true", help="Output JSON summary")
    args = ap.parse_args()

    results = run_checks()
    counts = {s: sum(1 for r in results if r["status"] == s) for s in ("PASS", "WARN", "SKIP", "FAIL")}
    if args.json:
        print(json.dumps({"counts": counts, "checks": results}, indent=2))
    else:
        print("========================================================================")
        print(" lumix_s5_research Static Doctor")
        print("========================================================================")
        for r in results:
            print(f"  [{r['status']:4s}] {r['name']:22s} {r['detail']}")
        print("------------------------------------------------------------------------")
        print(
            f"Summary: {counts['PASS']} PASS, {counts['WARN']} WARN, "
            f"{counts['SKIP']} SKIP, {counts['FAIL']} FAIL"
        )
    return 1 if counts["FAIL"] > 0 else 0


if __name__ == "__main__":
    sys.exit(main())

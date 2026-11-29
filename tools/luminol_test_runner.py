#!/usr/bin/env python3
"""Unified Luminol QEMU test runner with automatic failure bundles.

Layered workflow (see notes/LUMINOL_DEV_INFRA_AUDIT.md):
  * ``--suite minimal``  fast, hypothesis-specific probe (default iteration)
  * ``--suite p6|p5|menu|phase2`` one canonical suite
  * ``--suite canonical`` all canonical suites, stop on first failure
  * ``--only phase6`` / ``--only menu,phase6`` selected canonical suites
  * no arguments       full canonical sequence (same as --suite canonical)

The QMP/SVC/GDB port map lives in ``luminol_test_support.PORT_MAP``; the
selected entries are printed before launch, and ``--print-ports`` dumps the
whole map without starting QEMU.

Every run first executes ``tools/luminol_test_doctor.py``.  On failure the
runner collects a self-contained bundle under ``/tmp/luminol_failures/``:
logs, screenshots + pixel statistics, guest EEP/diag/cfg/hook snapshot,
ELF symbols, hook anchor comparison, flash paths + SHA-256, git state, and a
minimal-repro command.

Exit codes: 0 = all suites passed; 1 = test failure; 2 = doctor failure;
3 = timeout / infrastructure error.
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PY = sys.executable
TOOLS = os.path.join(ROOT, "tools")
sys.path.insert(0, TOOLS)

import luminol_test_support as support  # noqa: E402

SUITES = {
    "minimal": {
        "cmd": [os.path.join(TOOLS, "luminol_minimal_repro.py")],
        "dirs": [],
        "label": "minimal repro (hypothesis-specific)",
    },
    "phase6": {
        "cmd": [os.path.join(TOOLS, "luminol_phase6_lut_qemu_test.py")],
        "dirs": ["/tmp/p6_lut_verify"],
        "label": "Phase 6 LUT canonical",
    },
    "phase5": {
        "cmd": [os.path.join(TOOLS, "luminol_phase5_qemu_test.py")],
        "dirs": ["/tmp/p5_verify", "/tmp/p5_assets"],
        "label": "Phase 5 canonical",
    },
    "menu": {
        "cmd": [os.path.join(TOOLS, "luminol_menu_qemu_test.py")],
        "dirs": ["/tmp/s5_lmn_menu_verify"],
        "label": "Phase 4 menu canonical",
    },
    "phase2": {
        "cmd": [os.path.join(TOOLS, "luminol_qemu_test.py")],
        "dirs": ["/tmp/s5_lum_c"],
        "label": "Phase 2 3-gate canonical (UI + OSD + stub)",
    },
}
CANONICAL_ORDER = ("phase2", "menu", "phase5", "phase6")
ALIASES = {
    "p6": "phase6",
    "p5": "phase5",
    "p4": "menu",
    "p2": "phase2",
    "canonical": "canonical",
    "all": "canonical",
    "test-qemu": "canonical",
}


def _resolve_only(text: str):
    """Parse --only into canonical order; reject non-canonical suites."""
    names = set()
    for token in text.split(","):
        token = token.strip()
        if not token:
            continue
        name = ALIASES.get(token, token)
        if name == "canonical":
            names.update(CANONICAL_ORDER)
        elif name == "minimal":
            raise ValueError(
                "--only accepts canonical suites; use --suite minimal "
                "--phase p5|p6")
        elif name in SUITES:
            names.add(name)
        else:
            raise ValueError("unknown suite %r (want %s)" %
                             (token, ", ".join(CANONICAL_ORDER)))
    if not names:
        raise ValueError("--only needs at least one canonical suite")
    return [name for name in CANONICAL_ORDER if name in names]


def _port_entry(name, phase):
    key = "minimal-" + phase if name == "minimal" else name
    return support.PORT_MAP.get(key, {})


def _print_ports(names, phase):
    print("QEMU ports (central map: tools/luminol_test_support.py PORT_MAP):")
    for name in names:
        entry = _port_entry(name, phase)
        print("  %-8s qmp=%s svc=%s gdb=%s" % (
            name,
            entry.get("qmp", "n/a"),
            entry.get("svc", "n/a"),
            entry.get("gdb", "n/a"),
        ))


def _timestamp() -> str:
    return time.strftime("%Y%m%d-%H%M%S")


def _run_doctor():
    cmd = [PY, os.path.join(TOOLS, "luminol_test_doctor.py")]
    p = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True,
                       timeout=120, errors="replace")
    return p.returncode, p.stdout + p.stderr


def _stream(cmd, log_path, timeout):
    """Run cmd, tee stdout/stderr to console + log. Return (rc, timed_out)."""
    with open(log_path, "w", encoding="utf-8", errors="replace") as log:
        p = subprocess.Popen(
            cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            text=True, errors="replace", bufsize=1,
            env=dict(os.environ, PYTHONUNBUFFERED="1"),
        )

        def reader():
            assert p.stdout is not None
            for line in p.stdout:
                print(line, end="", flush=True)
                log.write(line)
            log.flush()

        t = threading.Thread(target=reader, daemon=True)
        t.start()
        timed_out = False
        try:
            rc = p.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            timed_out = True
            p.kill()
            rc = p.wait()
        t.join(timeout=5)
    return rc, timed_out


def _copy_capped(src, dst, cap=8 << 20):
    try:
        size = os.path.getsize(src)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(src, "rb") as fi, open(dst, "wb") as fo:
            remain = min(size, cap)
            while remain:
                chunk = fi.read(min(1 << 20, remain))
                if not chunk:
                    break
                fo.write(chunk)
                remain -= len(chunk)
        if size > cap:
            with open(dst + ".truncated", "w", encoding="ascii") as f:
                f.write(f"original={size} copied={cap}\n")
        return True
    except OSError:
        return False


def _image_stats(path):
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
            "size": [w, h],
            "mean": mean,
            "mean_all": round(sum(mean) / 3.0, 2),
            "unique_colors": len(colors) if colors is not None else None,
            "key_pixels": key,
        }
    except Exception as exc:
        return {"error": repr(exc)}


def _copy_images(bundle, suite, run_dir, start_time):
    img_dir = os.path.join(bundle, "images")
    os.makedirs(img_dir, exist_ok=True)
    candidates = []
    for d in [run_dir] + SUITES[suite]["dirs"]:
        if os.path.isdir(d):
            for root, _dirs, files in os.walk(d):
                for name in sorted(files):
                    if name.lower().endswith(".png"):
                        candidates.append(os.path.join(root, name))
    for pattern in ("/tmp/s5_lmn_*.png", "/tmp/s5_lum_*.png", "/tmp/s5_ui*.png"):
        import glob
        candidates.extend(sorted(glob.glob(pattern)))
    baseline = os.path.join(ROOT, "output/qemu/ui_normal_boot.png")
    if os.path.isfile(baseline):
        candidates.append(baseline)

    seen = set()
    stats = {}
    for src in candidates:
        key = os.path.realpath(src)
        if key in seen or not os.path.isfile(src):
            continue
        # Ignore stale artifacts from earlier runs, but always keep the
        # named baseline reference.
        if src != baseline:
            try:
                if os.path.getmtime(src) < start_time - 5.0:
                    continue
            except OSError:
                pass
        seen.add(key)
        seen.add(key)
        base = os.path.basename(src)
        dst = os.path.join(img_dir, base)
        n = 1
        while os.path.exists(dst):
            stem, ext = os.path.splitext(base)
            dst = os.path.join(img_dir, f"{stem}.{n}{ext}")
            n += 1
        try:
            shutil.copyfile(src, dst)
        except OSError:
            continue
        stats[os.path.basename(dst)] = _image_stats(dst)
    with open(os.path.join(bundle, "image_stats.json"), "w", encoding="utf-8") as f:
        json.dump(stats, f, indent=2, sort_keys=True)
    return stats


def _copy_guest(bundle, suite, run_dir):
    guest_dir = os.path.join(bundle, "guest", suite)
    os.makedirs(guest_dir, exist_ok=True)
    candidates = [os.path.join(run_dir, "guest"),
                  os.path.join(run_dir, "minimal", "guest"),
                  os.environ.get("LUMINOL_CAPTURE_DIR", "")]
    for root, dirs, _files in os.walk(run_dir):
        if os.path.basename(root) == "guest":
            candidates.append(root)
    for d in SUITES[suite]["dirs"]:
        candidates.append(os.path.join(d, "guest"))
    copied = []
    for d in candidates:
        if d and os.path.isdir(d):
            for name in sorted(os.listdir(d)):
                src = os.path.join(d, name)
                if os.path.isfile(src):
                    shutil.copyfile(src, os.path.join(guest_dir, name))
                    copied.append(os.path.join(guest_dir, name))
    if not copied:
        with open(os.path.join(guest_dir, "MISSING.txt"), "w",
                  encoding="utf-8") as f:
            f.write(
                "No guest_state.json/eep_64.bin found.\n"
                "The failure happened before the test's finally/capture hook, "
                "or the test does not call luminol_test_support."
                "capture_guest_state().\n"
            )
    return copied


def _copy_logs(bundle, suite, run_dir, start_time):
    log_dir = os.path.join(bundle, "logs")
    os.makedirs(log_dir, exist_ok=True)
    copied = []
    candidates = []
    for d in [run_dir] + SUITES[suite]["dirs"]:
        if os.path.isdir(d):
            for name in sorted(os.listdir(d)):
                if name.endswith((".err", ".uart", ".log", ".gdb")):
                    candidates.append(os.path.join(d, name))
    import glob
    for pattern in ("/tmp/s5_*.err", "/tmp/s5_*.uart"):
        candidates.extend(sorted(glob.glob(pattern)))
    seen = set()
    for src in candidates:
        key = os.path.realpath(src)
        if key in seen or not os.path.isfile(src):
            continue
        try:
            if os.path.getmtime(src) < start_time - 5.0:
                continue
        except OSError:
            pass
        seen.add(key)
        seen.add(key)
        base = os.path.basename(src)
        dst = os.path.join(log_dir, base)
        n = 1
        while os.path.exists(dst):
            stem, ext = os.path.splitext(base)
            dst = os.path.join(log_dir, f"{stem}.{n}{ext}")
            n += 1
        if _copy_capped(src, dst):
            copied.append(dst)
    return copied


def _write_nm(bundle):
    elf = os.path.join(ROOT, "output/luminol/mod_luminol_menu.elf")
    if not os.path.isfile(elf):
        return
    nm = shutil.which("arm-none-eabi-nm") or shutil.which("nm")
    if not nm:
        return
    try:
        p = subprocess.run([nm, "-nS", elf], cwd=ROOT, capture_output=True,
                           text=True, timeout=30, errors="replace")
        with open(os.path.join(bundle, "nm.txt"), "w", encoding="utf-8") as f:
            f.write(p.stdout)
        keys = ("__bss_end", "__bss_start", "g_cfg", "g_ctx", "g_lut",
                "g_swap", "g_bg", "feat_lut", "feat_menu", "feat_sfx",
                "luminol_menu_enter", "trampoline")
        with open(os.path.join(bundle, "nm_key.txt"), "w",
                  encoding="utf-8") as f:
            for line in p.stdout.splitlines():
                if any(k in line for k in keys):
                    f.write(line + "\n")
    except Exception as exc:
        with open(os.path.join(bundle, "nm.txt"), "w", encoding="utf-8") as f:
            f.write(f"nm failed: {exc}\n")


def _write_flash(bundle, suite, run_dir):
    entries = []
    candidates = [os.path.join(ROOT, "output/qemu/flash_full.bin")]
    for d in [run_dir] + SUITES[suite]["dirs"]:
        candidates.append(os.path.join(d, "flash_full.bin"))
    for path in candidates:
        if os.path.isfile(path):
            try:
                entries.append({
                    "path": path,
                    "size": os.path.getsize(path),
                    "sha256": support.sha256_file(path),
                    "kind": "baseline" if path.startswith(
                        os.path.join(ROOT, "output")) else "private",
                })
            except OSError as exc:
                entries.append({"path": path, "error": repr(exc)})
    with open(os.path.join(bundle, "flash.json"), "w", encoding="utf-8") as f:
        json.dump(entries, f, indent=2)
    return entries


def _write_eep_baseline(bundle):
    src = os.path.join(ROOT, "output/decrypted/eep_ow_a.bin")
    out = {}
    if os.path.isfile(src):
        try:
            with open(src, "rb") as f:
                f.seek(0x1A000)
                data = f.read(64)
            path = os.path.join(bundle, "eep_ow_a_stock_64.bin")
            with open(path, "wb") as f:
                f.write(data)
            out = {"source": src, "offset": "0x1A000", "size": len(data),
                   "sha256": support.sha256_file(path),
                   "note": "stock template, NOT the runtime guest EEP"}
        except OSError as exc:
            out = {"error": repr(exc)}
    with open(os.path.join(bundle, "eep_stock.json"), "w", encoding="utf-8") as f:
        json.dump(out, f, indent=2)


def _write_git(bundle):
    git = shutil.which("git")
    if not git:
        return
    with open(os.path.join(bundle, "git.txt"), "w", encoding="utf-8") as f:
        for label, args in (
            ("HEAD", ["rev-parse", "HEAD"]),
            ("status", ["status", "--porcelain=v1"]),
            ("diffstat", ["diff", "--stat"]),
        ):
            p = subprocess.run([git] + args, cwd=ROOT, capture_output=True,
                               text=True, timeout=20, errors="replace")
            f.write(f"$ git {' '.join(args)}\n{p.stdout}{p.stderr}\n")


def _write_key_lines(bundle, log_path):
    if not os.path.isfile(log_path):
        return
    keys = ("AssertionError", "Traceback", "Traceback (most recent call last)",
            "FAIL", "ERROR", "eep", "magic=", "sentinel", "mean=",
            "hook", "PHASE", "MINIMAL")
    out = []
    with open(log_path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            if any(k in line for k in keys):
                out.append(line.rstrip("\n"))
    with open(os.path.join(bundle, "key_lines.txt"), "w",
              encoding="utf-8") as f:
        f.write("\n".join(out[:400]) + "\n")


def create_bundle(suite, run_dir, log_path, rc, timed_out, doctor_text,
                  start_time):
    bundle_root = os.environ.get("LUMINOL_BUNDLE_DIR", "/tmp/luminol_failures")
    bundle = os.path.join(bundle_root, f"{_timestamp()}_{suite}_{rc}")
    os.makedirs(bundle, exist_ok=True)

    with open(os.path.join(bundle, "command.txt"), "w", encoding="utf-8") as f:
        f.write(" ".join(SUITES[suite]["cmd"]) + "\n")
        f.write(f"cwd={ROOT}\n")
        f.write(f"exit={rc} timed_out={timed_out}\n")
        f.write(f"run_dir={run_dir}\n")
    with open(os.path.join(bundle, "doctor.txt"), "w", encoding="utf-8") as f:
        f.write(doctor_text)
    _copy_capped(log_path, os.path.join(bundle, "test.log"), cap=64 << 20)
    _write_key_lines(bundle, log_path)
    _copy_guest(bundle, suite, run_dir)
    stats = _copy_images(bundle, suite, run_dir, start_time)
    _copy_logs(bundle, suite, run_dir, start_time)
    _write_nm(bundle)
    hooks = support.hook_sites_snapshot()
    with open(os.path.join(bundle, "hook_sites.json"), "w",
              encoding="utf-8") as f:
        json.dump(hooks, f, indent=2)
    flash = _write_flash(bundle, suite, run_dir)
    _write_eep_baseline(bundle)
    _write_git(bundle)

    env_lines = [f"{k}={v}" for k, v in sorted(os.environ.items())
                 if k.startswith("PVC03V_") or k.startswith("LUMINOL_")]
    with open(os.path.join(bundle, "env.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(env_lines) + "\n")

    repro = [
        "# 1. Re-run doctor (must pass before QEMU).",
        "make doctor",
        "# 2. Minimal repro for the current hypothesis (default p6).",
        "make repro",
        "#    P5 save-exit frame probe:",
        "make repro PHASE=p5",
        "# 3. Only after minimal repro is understood: canonical suite.",
        f"make test-{suite}" if suite in ("phase5", "phase6", "menu", "phase2")
        else "make test-canonical",
    ]
    with open(os.path.join(bundle, "repro.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(repro) + "\n")

    p58 = {k: v for k, v in stats.items() if "p5_8d" in k.lower()}
    with open(os.path.join(bundle, "SUMMARY.md"), "w", encoding="utf-8") as f:
        f.write(f"# Luminol failure bundle: {suite}\n\n")
        f.write(f"- exit code: `{rc}`\n- timed out: `{timed_out}`\n")
        f.write(f"- run dir: `{run_dir}`\n")
        f.write(f"- doctor: see `doctor.txt`\n")
        f.write(f"- test log: `test.log`\n")
        f.write(f"- guest state: `guest/{suite}/`\n")
        f.write(f"- images: `images/` ({len(stats)} PNG)\n")
        if p58:
            f.write("\n## p5_8d frame statistics\n\n")
            for name, st in p58.items():
                f.write(f"- `{name}`: {json.dumps(st, ensure_ascii=False)}\n")
        f.write("\n## Flash images\n\n")
        for e in flash:
            f.write(f"- `{e.get('path')}` sha256={e.get('sha256', 'n/a')}\n")
        f.write("\n## Next step\n\n")
        f.write("Stop blind retries. Inspect `guest/`, `images/image_stats.json`, "
                "`hook_sites.json`, then run the smallest `make repro` command "
                "that isolates the hypothesis.  Do not run canonical again "
                "until the minimal repro is understood.\n")
    print(f"\nFailure bundle: {bundle}")
    return bundle


def run_suite(name, phase, bundle_dir, timeout, doctor_text):
    os.environ["LUMINOL_BUNDLE_DIR"] = bundle_dir
    run_dir = os.path.join("/tmp/luminol_runs", f"{_timestamp()}_{name}")
    os.makedirs(run_dir, exist_ok=True)
    log_path = os.path.join(run_dir, "test.log")
    cmd = [PY] + list(SUITES[name]["cmd"])
    if name == "minimal":
        cmd += ["--phase", phase, "--out-dir", os.path.join(run_dir, "minimal")]
    print(f"\n=== {SUITES[name]['label']} ===")
    print("$", " ".join(cmd), flush=True)
    start_time = time.time()
    rc, timed_out = _stream(cmd, log_path, timeout)
    if rc == 0 and not timed_out:
        print(f"PASS {name} (log: {log_path})")
        return True
    create_bundle(name, run_dir, log_path, rc, timed_out, doctor_text,
                  start_time)
    return False


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--suite", default=None,
                    choices=sorted(set(SUITES) | set(ALIASES)),
                    help="one suite, or canonical/all (default: canonical)")
    ap.add_argument("--only", metavar="SUITE[,SUITE...]",
                    help="selected canonical suites in canonical order, "
                         "e.g. phase6 or menu,phase6")
    ap.add_argument("--phase", default="p6", choices=("p5", "p6"),
                    help="phase for --suite minimal (default p6)")
    ap.add_argument("--bundle-dir", default="/tmp/luminol_failures")
    ap.add_argument("--timeout", type=int, default=3600,
                    help="per-suite timeout seconds (default 3600)")
    ap.add_argument("--no-doctor", action="store_true",
                    help="skip the preflight gate (not recommended)")
    ap.add_argument("--print-ports", action="store_true",
                    help="print the central QMP/SVC/GDB map and exit")
    args = ap.parse_args()

    if args.print_ports:
        print("QEMU ports (central map: tools/luminol_test_support.py "
              "PORT_MAP):")
        for key, entry in support.PORT_MAP.items():
            print("  %-16s qmp=%s svc=%s gdb=%s" % (
                key, entry.get("qmp", "n/a"), entry.get("svc", "n/a"),
                entry.get("gdb", "n/a")))
        return 0

    if args.suite and args.only:
        ap.error("use either --suite or --only, not both")
    if args.only:
        try:
            selected = _resolve_only(args.only)
        except ValueError as exc:
            ap.error(str(exc))
    else:
        suite = ALIASES.get(args.suite, args.suite) if args.suite else "canonical"
        if suite == "canonical":
            selected = list(CANONICAL_ORDER)
        else:
            selected = [suite]

    try:
        support.assert_private_flash(os.environ)
    except RuntimeError as exc:
        print("REFUSING to start QEMU: %s" % exc)
        return 2

    doctor_text = ""
    if not args.no_doctor:
        rc, doctor_text = _run_doctor()
        print(doctor_text)
        if rc != 0:
            print("REFUSING to start QEMU: doctor failed.")
            return 2

    _print_ports(selected, args.phase)
    for name in selected:
        if not run_suite(name, args.phase, args.bundle_dir,
                         args.timeout, doctor_text):
            return 1
    if len(selected) > 1:
        print("\nCANONICAL PASS: " + ", ".join(selected))
    elif args.only:
        print("\nCANONICAL SUBSET PASS: " + selected[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())

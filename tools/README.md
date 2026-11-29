# `tools/` — Utilities & Risk Classification

All scripts are executable directly (`./tools/<script>`) or via `/opt/venv/bin/python3`.

## Recommended workflow (Luminol / S5 mod development)

Do **not** start with a 22 s QEMU boot. Use the layered gate:

```sh
make module                 # clean rebuild LUMINOL.BIN + mod_hello.bin (-Werror + BSS assert)
make doctor                 # 29-check static gate (make doctor-json for JSON output)
make repro                  # minimal P6 hypothesis probe (default iteration entry)
make repro PHASE=p5         # minimal P5 Save & Exit frame probe
make test-commit-lite       # 512 B commit-lite vs RAM ONLY NAND trace proof
make test-phase6            # Phase 6 canonical (3D LUT direct output)
make test-phase5            # Phase 5 canonical (4 features + 6/6 wallpaper hook restore)
make test-menu              # Phase 4 canonical (Control Center FDL UI + eep_ow)
make test-phase2            # Phase 2 3-gate canonical (UI + OSD + 7-case stub)
make test-qemu              # full canonical: phase2 -> commit-lite -> menu -> phase5 -> phase6
python3 tools/luminol_test_runner.py --only commit-lite,phase6   # selected canonical subset
make ports                  # print central QMP/SVC/GDB PORT_MAP
make package                # resident stub + V2.0 UPD (doctor-gated, no flashing)
make clean-runs             # clean /tmp/luminol_runs & /tmp/luminol_failures
```

- `make repro` is the default iteration entry, **not** an acceptance test.
- `make test-qemu` is the only QEMU acceptance; it stops on the first failure and
  writes a failure bundle under `/tmp/luminol_failures/<ts>_<suite>_<rc>/`
  (logs, screenshots + pixel stats, guest EEP/diag/cfg/hooks, ELF `nm`,
  hook anchors, flash path + SHA-256, git state).
- `make doctor` must PASS before any QEMU run. If it fails, fix the workspace
  instead of debugging the guest.
- QEMU passing does **not** mean real-hardware passing. See
  [`notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md`](../notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md)
  §0.2 and [`notes/REAL_HARDWARE_TEST_PLAN.md`](../notes/REAL_HARDWARE_TEST_PLAN.md)
  for the real-S5 retest checklist (SD boot, eep A/B, power loss, NAND,
  panel, rollback).

The detailed harness protocols, layered workflow, time budget (45/60/30 min + 2
canonical runs), and failure bundle spec are in
[`notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md`](../notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md).

## 1. QEMU & Offline Debugging (Safe — Local Host Only)

| Tool | Purpose |
|---|---|
| `luminol_test_doctor.py` | 29-check static preflight (`--json`, `-q`): artifacts, LMNL CRC, BSS `0x06380000` red line + linker `ASSERT`, 64 B `g_cfg`, scratch registry, zero `0x068324CB` calls, hook anchors, `pvc03v.c` dual-copy parity, unique `PORT_MAP`, `/tmp` private flash, zero hardcoded `.bss`, assets & git hygiene. |
| `luminol_test_runner.py` | Unified suite runner (`minimal`, `phase2`, `commit-lite`, `menu`, `phase5`, `phase6`, `canonical`), `--only` subset selection, `--print-ports`, per-suite timing, doctor gate, and automatic `/tmp/luminol_failures/` bundles. |
| `luminol_minimal_repro.py` | Minimal hypothesis probes (`QemuSession`-backed): P6 hook/bake/restore with built-in CINEWARM; P5 Save & Exit frame stats. Unconditional private `/tmp` flash + bounded readiness poll. |
| `luminol_test_support.py` | Single-source shared harness library: `QemuSession`, unified `gdb_call()` / `gdb_invoke_run_mem()`, `PORT_MAP`, `PROGRAM_ANCHORS` / `POSTBOOT1_ANCHORS`, `prepare_private_flash()`, `decode_lmcf()`, `read_diag()`, `elf_symbols()`, `capture_guest_state()`, `image_stats()`. |
| `s5_qemu_run.py` | Timed `pvc03v` QEMU run driver with QMP screendump (PNG), optional `--pmem` guest RAM capture, `--svc` service socket, `--program` / `--no-program-loader` NAND cold-boot, and UART/stderr logging. |
| `s5svc_qemu.py` | QEMU Unix-socket backend (`S5_SVC_BACKEND=qemu`) API-compatible with `s5svc_linux.Service`, letting `s5_status.py` / `s5_load_program.py` target `pvc03v`. |
| `s5_svc_selftest.py` | End-to-end acceptance test for `PVC03V_SVC=1` (`s5_status.py` + `s5_load_program.py` push/verify/restore + baseline flash SHA-256 check). |
| `luminol_wallpaper_qemu_test.py` | Wallpaper decoder canonical suite (`make test-wallpaper`): decodes `tools/fixtures/wallpaper/*` with the real on-camera decoder in QEMU and pixel-compares against PIL (JPEG 4:2:0/4:2:2/4:4:4/gray, 24-bit BMP), plus progressive (`-8`) and truncated (`-3`) rejects. |
| `luminol_hub_render_ab.py` | Manual A/B pixel comparison of the Hub render between two `LUMINOL.BIN` builds (same key script in QEMU, per-step diff). Use when changing Hub drawing/performance code; expect 0 differing pixels. Not part of `make test-qemu`. |
| `check_docs.py` | Documentation integrity gate (`make docs-check`, also run by `make doctor` as `docs.integrity`): active-doc links resolve, no orphan `notes/*.md` missing from `notes/INDEX.md`, `START_HERE.md` facts marker matches the built `LUMINOL.BIN`. |
| `luminol_commit_lite_qemu_test.py` | Verifies 512 B `commit-lite` vs `RAM ONLY` via `PVC03V_NAND_TRACE=1` (0 NAND ops for RAM ONLY; exact 2 ERASE / 128 PROGRAM on `L=109/110` `eep_ow` A/B only, zero `history`/`lens_hist` touch). |
| `luminol_qemu_test.py` | Phase 2 QEMU `pvc03v` 3-gate acceptance suite for Luminol (`red-zone audit`, Cortex-A7 7-case stub verification using ELF-derived `mod_hello`, normal UI + factory OSD regressions). |
| `luminol_menu_qemu_test.py` | Phase 4 menu + `eep_ow` LMCF persistence suite (private `/tmp` flash). |
| `luminol_phase5_qemu_test.py` | Phase 5 four-feature suite (wallpaper, WAV SFX, spec unlocker, MemDiag) + `eep_ow` persistence. |
| `luminol_phase6_lut_qemu_test.py` | Phase 6 LUT suite (`.cube`/0xBEEF, CDU hook, skip conditions, Fast/Lossless/BW, playback fix, eep slots). |
| `run_gdb.sh` | Starts `pvc03v` halted at reset (`-S -gdb tcp::1234`) with the standard full-chain UI environment for `gdb-multiarch`. |
| `parse_feed_all.py` | Decodes the real camera `L -> P` resource block map in `output/qemu/feed_all.bin`. |
| `fnlookup.py` | Looks up VA/function entries in a local Ghidra decompilation `_index.csv` (if generated under `output/decompiled/program/`). |

## 2. Offline Firmware & Payload Utilities (Safe — Local Files Only)

| Tool | Purpose |
|---|---|
| `s5_5round_scan.py` | Verifies 5-round / 10-round AES-128-CBC keys against `official_firmware/S5___V29.bin` partitions (reproduces the slot-88 41/41 PASS proof). |
| `mk_sfx_bin.py` | Builds a standalone ARM Thumb `LUMIX_SFX.BIN` user binary for custom focus-beep PCM replacement via SD sideload. |
| `mk_custom_v27.py` | Builds customized V2.90 -> V2.70 (`我要玩原神`) derived partitions, staged minimal UPD containers (`MC801*.upd`), and QEMU image `output/custom_v27/flash_v27.bin` (strictly read-only on official assets). |
| `mk_custom_upd.py` | General Plan-B custom firmware UPD repacker (`--body-ver`, `--pkg-ver`, `--plan-b`, `--luminol`, `--menu-text`) producing safe minimal unsigned+SHA-256 packages. |
| `mk_luminol.py` | Packs and inspects 64-byte `LMNL` header + CRC32 SD modules (`LUMINOL.BIN`) for the Luminol resident modloader. |

## 3. Camera Service-USB — Read-Only (`04da:2370`, USB 2.0 High Speed)

| Tool | Purpose | Risk |
|---|---|---|
| `s5_status.py` | Prints body version, signature flag (`0x8631801A`), focus hook state, sideload markers, and sound table summary. | Read-only |
| `s5_usb_diag.py` | Step-by-step USB enumeration and service-protocol handshake diagnostics. | Read-only |
| `s5_read_markers.py` | Reads `0x8F300000` diagnostic marker slots written by `probe_combo` / `exfat_load` / `LUMIX.BIN`. | Read-only |

## 4. Camera Service-USB — Volatile RAM Write & Staged Updater (`--yes` Gated)

> Always connect via USB 2.0 (SuperSpeed resets the S5 service USB stack). Read [`notes/RECOVERY_AND_SAFETY.md`](../notes/RECOVERY_AND_SAFETY.md) before using `s5_stage_ctrl.py push-flash`.

| Tool | Purpose | Risk |
|---|---|---|
| `s5_service_usb.py` | Service-mode USB client (`read`, `write`, `dump`, `flag`). Write subcommands require `--yes`. | Volatile RAM write |
| `s5svc_linux.py` | Linux `pyusb` transport library backing `s5_service_usb.py` and `s5_status.py`. | Library |
| `s5_load_program.py` | Pushes a Thumb payload to `0x86370000` and installs/restores the focus hook at `0x8647994C`. | Volatile RAM write |
| `luminol_dryrun_ctrl.py` | Zero-flash Phase 3 real-hardware dry-run controller for Luminol (`push` stub+trigger to volatile RAM, `status` read `0x8F300000`, `restore`). | Volatile RAM write |
| `s5_stage_ctrl.py` | Staged Service-USB updater controller (`status`, `push-dryrun` read-only pre-check, `push-flash --crc HEX --yes` CRC32-interlocked NAND write via official `s5_upd_main`, `restore`). | RAM write / **NAND flash write (`push-flash`)** |

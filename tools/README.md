# `tools/` — Utilities & Risk Classification

All scripts are executable directly (`./tools/<script>`) or via `/opt/venv/bin/python3`.

## Recommended workflow (Luminol / S5 mod development)

Do **not** start with a 22 s QEMU boot. Use the layered gate:

```sh
make module                 # clean rebuild LUMINOL.BIN (zero warnings)
make doctor                 # static gate: BSS red line, cfg, scratch, hooks, flash, assets
make repro                  # minimal P6 hypothesis probe (default iteration entry)
make repro PHASE=p5         # minimal P5 Save & Exit frame probe
make test-phase6            # one canonical suite (after the minimal repro is understood)
make test-phase5            # Phase 5 canonical
make test-menu              # Phase 4 canonical
make test-phase2            # Phase 2 3-gate canonical (UI + OSD + stub)
make test-qemu              # canonical: phase2 -> menu -> phase5 -> phase6
python3 tools/luminol_test_runner.py --only menu,phase6   # selected canonical subset
python3 tools/luminol_test_runner.py --print-ports        # central QMP/SVC/GDB map
make package                # resident stub + V2.0 UPD (no flashing)
```

- `make repro` is the default iteration entry, **not** an acceptance test.
- `make test-qemu` is the only QEMU acceptance; it stops on the first failure and
  writes a failure bundle under `/tmp/luminol_failures/<ts>_<suite>_<rc>/`
  (logs, screenshots + pixel stats, guest EEP/diag/cfg/hooks, ELF `nm`,
  hook anchors, flash path + SHA-256, git state).
- `make doctor` must PASS before any QEMU run. If it fails, fix the workspace
  instead of debugging the guest.
- QEMU passing does **not** mean real-hardware passing. See
  [`notes/LUMINOL_DEV_INFRA_AUDIT.md`](../notes/LUMINOL_DEV_INFRA_AUDIT.md)
  §6 for the real-S5 retest checklist (SD boot, eep A/B, power loss, NAND,
  panel, rollback).

The detailed rationale, time budget (45/60/30 min + 2 canonical runs) and
P0/P1/P2 gaps are in
[`notes/LUMINOL_DEV_INFRA_AUDIT.md`](../notes/LUMINOL_DEV_INFRA_AUDIT.md).

## 1. QEMU & Offline Debugging (Safe — Local Host Only)

| Tool | Purpose |
|---|---|
| `luminol_test_doctor.py` | Fast static preflight/governance: build artifacts, LMNL header/CRC, BSS `0x06380000` red line, 64 B `g_cfg`, scratch registry, hook instruction anchors, `pvc03v.c` dual-copy equality, private `/tmp` flash, assets SHA-256, temp-file/git hygiene. No QEMU boot. |
| `luminol_test_runner.py` | Unified suite runner (`minimal`, `phase2`, `menu`, `phase5`, `phase6`, `canonical`), `--only` canonical subsets, `--print-ports`, doctor gate, and automatic failure bundles. |
| `luminol_minimal_repro.py` | Minimal hypothesis probes: P6 hook/bake/restore with built-in CINEWARM; P5 Save & Exit frame stats. Unconditional private `/tmp` flash + readiness poll. |
| `luminol_test_support.py` | Shared failure-forensics library: guest EEP/diag/cfg/hook snapshot, screenshot mean/unique/key pixels, hook-anchor snapshot, SHA-256, central QMP/SVC/GDB `PORT_MAP`, and the writable-baseline flash guard. |
| `s5_qemu_run.py` | Timed `pvc03v` QEMU run driver with QMP screendump (PNG), optional `--pmem` guest RAM capture, `--svc` service socket, `--program` / `--no-program-loader` NAND cold-boot, and UART/stderr logging. |
| `s5svc_qemu.py` | QEMU Unix-socket backend (`S5_SVC_BACKEND=qemu`) API-compatible with `s5svc_linux.Service`, letting `s5_status.py` / `s5_load_program.py` target `pvc03v`. |
| `s5_svc_selftest.py` | End-to-end acceptance test for `PVC03V_SVC=1` (`s5_status.py` + `s5_load_program.py` push/verify/restore + baseline flash SHA-256 check). |
| `luminol_qemu_test.py` | Phase 2 QEMU `pvc03v` 3-gate acceptance suite for Luminol (`red-zone audit`, Cortex-A7 7-case stub verification, normal UI + factory OSD regressions). |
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

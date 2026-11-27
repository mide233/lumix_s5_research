# `tools/` — Utilities & Risk Classification

All scripts are executable directly (`./tools/<script>`) or via `/opt/venv/bin/python3`.

## 1. QEMU & Offline Debugging (Safe — Local Host Only)

| Tool | Purpose |
|---|---|
| `s5_qemu_run.py` | Timed `pvc03v` QEMU run driver with QMP screendump (PNG), optional `--pmem` guest RAM capture, `--svc` service socket, `--program` / `--no-program-loader` NAND cold-boot, and UART/stderr logging. |
| `s5svc_qemu.py` | QEMU Unix-socket backend (`S5_SVC_BACKEND=qemu`) API-compatible with `s5svc_linux.Service`, letting `s5_status.py` / `s5_load_program.py` target `pvc03v`. |
| `s5_svc_selftest.py` | End-to-end acceptance test for `PVC03V_SVC=1` (`s5_status.py` + `s5_load_program.py` push/verify/restore + baseline flash SHA-256 check). |
| `luminol_qemu_test.py` | Phase 2 QEMU `pvc03v` 3-gate acceptance suite for Luminol (`red-zone audit`, Cortex-A7 7-case stub verification, normal UI + factory OSD regressions). |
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

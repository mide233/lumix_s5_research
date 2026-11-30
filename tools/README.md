# `tools/` — Research, QEMU & Service-USB Utilities

All scripts are executable directly (`./tools/<script>`) or via `/opt/venv/bin/python3`.

> **Note**: Production Luminol DevKit build, `.s5p` packaging, DevLink USB-C PTP CLI (`s5_dev.py`), Safe-Updater v2.1, and plugin QEMU test suites live in **[`LumiMod/Luminol`](https://github.com/LumiMod/Luminol)** (`playground/Luminol/tools/`).

## 1. Repository Health, Docs & Offline Analysis (Safe — Local Host Only)

| Tool | Purpose |
|---|---|
| `research_doctor.py` | Fast static health check (`make doctor`, `--json`): verifies `qemu/pvc03v.c` parity across `qemu/`, `tools_re/`, and `playground/Luminol/`, QEMU binary availability, read-only official/decrypted dumps, and doc integrity. |
| `check_docs.py` | Documentation integrity gate (`make docs-check`, also invoked by `research_doctor.py`): verifies all active Markdown relative links resolve and every `notes/*.md` is registered in `notes/INDEX.md`. |
| `s5_5round_scan.py` | Verifies 5-round / 10-round AES-128-CBC keys against `official_firmware/S5___V29.bin` partitions (reproduces the slot-88 41/41 PASS proof). |
| `parse_feed_all.py` | Decodes the real camera `L -> P` resource block map in `output/qemu/feed_all.bin`. |
| `fnlookup.py` | Looks up VA/function entries in a local Ghidra decompilation `_index.csv` (if generated under `output/decompiled/program/`). |

## 2. QEMU `pvc03v` Runners & Service-Channel Debugging (Safe — Local Host Only)

| Tool | Purpose |
|---|---|
| `s5_qemu_run.py` | Timed `pvc03v` QEMU run driver (`make qemu-smoke`) with QMP screendump (PNG), optional `--pmem` guest RAM capture, `--svc` service socket, NAND cold-boot, and UART/stderr logging. |
| `s5svc_qemu.py` | QEMU Unix-socket backend (`S5_SVC_BACKEND=qemu`) API-compatible with `s5svc_linux.Service`, letting `s5_status.py` / `s5_load_program.py` target `pvc03v`. |
| `s5_svc_selftest.py` | End-to-end acceptance test (`make test-svc`) for `PVC03V_SVC=1` (`s5_status.py` + `s5_load_program.py` push/verify/restore + baseline flash SHA-256 check). |
| `run_gdb.sh` | Starts `pvc03v` halted at reset (`-S -gdb tcp::1234`) with the standard full-chain UI environment for `gdb-multiarch`. |

## 3. Camera Service-USB — Read-Only (`04da:2370`, USB 2.0 High Speed)

| Tool | Purpose | Risk |
|---|---|---|
| `s5_status.py` | Prints body version, signature flag (`0x8631801A`), focus hook state, and sound table summary. | Read-only |
| `s5_usb_diag.py` | Step-by-step USB enumeration and service-protocol handshake diagnostics. | Read-only |

## 4. Camera Service-USB — Volatile RAM Write (`--yes` Gated)

> Always connect via USB 2.0 (SuperSpeed resets the S5 service USB stack). Read [`notes/RECOVERY_AND_SAFETY.md`](../notes/RECOVERY_AND_SAFETY.md) before writing RAM.

| Tool | Purpose | Risk |
|---|---|---|
| `s5_service_usb.py` | Service-mode USB client (`read`, `write`, `dump`, `flag`). Write subcommands require `--yes`. | Volatile RAM write |
| `s5svc_linux.py` | Linux `pyusb` transport library backing `s5_service_usb.py` and `s5_status.py`. | Library |
| `s5_load_program.py` | Pushes a Thumb diagnostic payload to `0x86370000` and installs/restores the focus hook at `0x8647994C`. | Volatile RAM write |

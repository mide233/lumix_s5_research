# `tools/` — Utilities & Risk Classification

All scripts are executable directly (`./tools/<script>`) or via `/opt/venv/bin/python3`.

## 1. QEMU & Offline Debugging (Safe — Local Host Only)

| Tool | Purpose |
|---|---|
| `s5_qemu_run.py` | Timed `pvc03v` QEMU run driver with QMP screendump (PNG), optional `--pmem` guest RAM capture, `--program`/`--no-program-loader` cold-boot controls, `--sd IMAGE` SDHCI card, and UART/stderr logging. |
| `nand_selftest.py` / `.S` | Bare-metal NAND acceptance: erase all-`0xFF`, page program/readback, cold persistence, bad-block/ECC/power-loss semantics, baseline-hash protection. |
| `mk_sd_fat32.py` | Builds an MBR + FAT32 SD image containing `MC801.UPD` for the QEMU SDHCI model. |
| `sdhci_selftest.py` / `.S` | Bare-metal SDHCI + virtual-card acceptance (CMD0/8/55/41/2/3/7/16/17, sector-0 MBR signature). |
| `s5svc_qemu.py` | QEMU chardev backend for the 16/1030-byte service protocol (`0x5C`/`0x9B`/`0x9C`), API-compatible with `s5svc_linux.Service`. |
| `s5_svc_selftest.py` | End-to-end M2 acceptance: boots the official chain, runs `s5_status.py` and `s5_load_program.py` over the QEMU service socket, verifies baseline hash. |
| `input_selftest.py` | M3a acceptance: navigates the official wizard → timezone → clock → popup → main menu, injects ISO/Fn1/Fn5/joystick keys, and verifies mode/drive dials, battery, AUX, card-door, and power lever through the service protocol. |
| `audio_payload.S` / `audio_selftest.py` | M3b acceptance: posts the official UI sound message `{type=0,id=1,variant=1}` to queue #17 after boot, then validates the captured 44.1 kHz mono s16le WAV (queue → consumer → sound table → AVIO/DMA). |
| `power_selftest.py` | M3c acceptance: QMP stop/cont sleep/wake, virtual power-lever shutdown (black screen, process alive), cold power-on in a fresh process, optional NAND write-in-flight SIGKILL power-loss check. |
| `nand_boot_selftest.py` | M4a acceptance: restores image3's real NAND probe in a private flash copy, boots without `-device loader`, and verifies the `PVC03V_NAND_BOOT` boot-ROM assist loads program from NAND page 256 into `0x86280000` and reaches the 960×640 UI. |
| `custom_boot_selftest.py` | M4b acceptance: cold boots the host-built `output/custom_v27/flash_v27.bin` without `-device loader`, verifies the UI and reads program version `0x0270` from VA `0x863B0000`. |
| `liveview_selftest.py` | M5a acceptance: navigates to Live View, enables `PVC03V_LIVEVIEW_TEST_PATTERN=1`, and verifies the SMPTE bars are visible behind the official HUD. |
| `run_gdb.sh` | Starts `pvc03v` halted at reset (`-S -gdb tcp::1234`) with the standard full-chain UI environment for `gdb-multiarch`. |
| `parse_feed_all.py` | Decodes the real camera `L -> P` resource block map in `output/qemu/feed_all.bin`. |
| `fnlookup.py` | Looks up VA/function entries in a local Ghidra decompilation `_index.csv` (if generated under `output/decompiled/program/`). |

## 2. Offline Firmware & Payload Utilities (Safe — Local Files Only)

| Tool | Purpose |
|---|---|
| `s5_5round_scan.py` | Verifies 5-round / 10-round AES-128-CBC keys against `official_firmware/S5___V29.bin` partitions (reproduces the slot-88 41/41 PASS proof). |
| `mk_sfx_bin.py` | Builds a standalone ARM Thumb `LUMIX_SFX.BIN` user binary for custom focus-beep PCM replacement via SD sideload. |
| `mk_custom_v27.py` | Builds customized V2.90 -> V2.70 (`我要玩原神`) derived partitions, staged minimal UPD containers (`MC801*.upd`), and QEMU image `output/custom_v27/flash_v27.bin` (strictly read-only on official assets). |

## 3. Camera Service-USB — Read-Only (`04da:2370`, USB 2.0 High Speed)

| Tool | Purpose | Risk |
|---|---|---|
| `s5_status.py` | Prints body version, signature flag (`0x8631801A`), focus hook state, sideload markers, and sound table summary. | Read-only |
| `s5_usb_diag.py` | Step-by-step USB enumeration and service-protocol handshake diagnostics. | Read-only |
| `s5_read_markers.py` | Reads `0x8F300000` diagnostic marker slots written by `probe_combo` / `exfat_load` / `LUMIX.BIN`. | Read-only |

## 4. Camera Service-USB — Volatile RAM Write (`--yes` Gated, Zero Flash Writes)

> These tools only touch volatile camera RAM (cleared on battery pull); none of them support or perform flash writes. Always connect via USB 2.0 (SuperSpeed resets the S5 service USB stack).

| Tool | Purpose | Risk |
|---|---|---|
| `s5_service_usb.py` | Service-mode USB client (`read`, `write`, `dump`, `flag`). Write subcommands require `--yes`. | Volatile RAM write |
| `s5svc_linux.py` | Linux `pyusb` transport library backing `s5_service_usb.py` and `s5_status.py`. | Library |
| `s5_load_program.py` | Pushes a Thumb payload to `0x86370000` and installs/restores the focus hook at `0x8647994C`. | Volatile RAM write |

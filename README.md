# Panasonic LUMIX DC-S5 Firmware Research & QEMU `pvc03v` Emulator

End-to-end research workspace for the Panasonic LUMIX DC-S5 (SoC `panasonic,pvc03v`, 4× Cortex-A7, firmware V2.90):

- **Full-system QEMU `pvc03v` emulator** running the unmodified official boot chain (`loader1 -> loader2 -> image3 -> program`) + 567 NAND resource blocks, DMP SMAPH-H OpenVG UI rendering, and hardware ADC/GPIO camera button input (first-boot Time Zone/Clock Set wizard, Live View HUD, full Main Menu, Version Display, Playback, and factory OSD self-test).
- **Complete V2.90 firmware decryption & static analysis** (5-round AES-128-CBC key recovered, 48 partitions decrypted and SHA-verified, 14-module reconstructed reference source tree in `src/`).
- **Safe custom firmware workflow & 4-channel recovery framework** (real-hardware verified 4-byte Plan B official-menu update unlock flashing self-repacked `S5___V28.bin` directly via the camera menu with CRC32 + SHA-256 intact, 100% stock `S5___V29.bin` rollback, AND real-hardware verified Channel 4 early-boot blind-flash unbrick via `Self-Timer + AF-ON + PLAY`; see [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md)).

---

## Quick Start

### 1. Build QEMU (`pvc03v`)
```sh
./qemu/build_qemu.sh
# builds tools_re/qemu-build/qemu-system-arm from qemu/pvc03v.c + qemu/patches/
```

### 2. Run Interactive Camera UI in QEMU
```sh
# Start full official firmware chain (exposes QMP at /tmp/pvc03v.qmp; optional VNC via PVC03V_VNC=:1)
PVC03V_VNC=:1 ./qemu/run_full.sh /tmp/s5.uart
```
In another shell (after ~20 s boot):
```sh
./qemu/screen.py /tmp/shot.png    # capture 960x640 LCD screenshot
./qemu/keys.py enter              # MENU/SET (default --hold 1500 ms)
./qemu/keys.py right              # D-pad right (up/down/left/right)
./qemu/keys.py back               # DELETE/BACK (exit wizard / dialog)
./qemu/keys.py p                  # PLAY (Playback mode)
```

### 3. Run Automated Regressions
```sh
# Normal official UI boot (45 s) -> /tmp/s5_ui.png
./tools/s5_qemu_run.py --tag ui --seconds 45 --env PVC03V_DMP_TRACE=1

# Factory OSD self-test (45 s) -> Plane A byte-identical to output/qemu/osd_final_planeA.bin
./tools/s5_qemu_run.py --tag final --seconds 45 --env PVC03V_OSD_SELFTEST=1 \
  --pmem 0x8DC00000:0x2D0000:planeA.bin
```

---

## Onboarding Guide (Humans & Agents)

Read in this order to get full context with zero guesswork:

1. [`HANDOFF.md`](HANDOFF.md) — Current verified state, key hardware addresses, build/test commands, and constraints.
2. [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md) — **Mandatory safety & recovery guide** (4-tier failure boundary, 4 recovery channels, and 5 anti-brick rules before flashing any custom firmware).
3. [`notes/INDEX.md`](notes/INDEX.md) — Master index of all technical notes, dumps, and tools.
4. [`notes/QEMU.md`](notes/QEMU.md) — Authoritative technical reference for the `pvc03v` QEMU machine, DMP GPU, and input model.
5. [`notes/VERIFIED_FACTS.md`](notes/VERIFIED_FACTS.md) — Hardware-verified facts ledger (takes precedence over older exploratory notes).
6. [`src/README.md`](src/README.md) — Navigation for the 14-module reconstructed firmware source tree.
7. [`.devcontainer/README.md`](.devcontainer/README.md) — Dev container, USB 2.0 passthrough, and heavy tool (`Ghidra 12.2` / `QEMU 8.2.2`) provisioning via `provision-re-tools.sh`.

> **Moving to another machine (non-tracked local data to copy manually)**: `official_firmware/`, `output/decrypted/`, `output/qemu/` (132 MiB `flash_full.bin` + baselines), `output/s5_*_ram.bin` & `output/s5_flash_*.bin` (unique hardware dumps), and `third_part_information/`. Everything under `tools_re/` is reproducible via `bash .devcontainer/scripts/provision-re-tools.sh`.

---

## Workspace Layout

| Path | Tracked | Contents |
|---|---|---|
| `qemu/` | Yes | `pvc03v.c` machine model, QEMU 8.2.2 patches, flash builders, runners, `screen.py`, `keys.py`, self-test demo |
| `tools/` | Yes | QEMU runners/GDB launcher, service-USB clients, payload/key utilities (see [`tools/README.md`](tools/README.md)) |
| `notes/` | Yes | Structured technical documentation & RE records (see [`notes/INDEX.md`](notes/INDEX.md)) |
| `src/` | Yes | Reconstructed C reference source across 14 firmware subsystems (see [`src/README.md`](src/README.md)) |
| `analysis/` | Yes | Structured JSON datasets (`partitions.json`, `psm_type_table.json`) & UPD parser (`upd_parse.py`) |
| `payloads/` | Yes | Camera RAM diagnostic & staged-updater ARM Thumb payloads (`s5_res_dump.c`, `s5_upd_dryrun.c`, `s5_upd_flash.c`) |
| `.devcontainer/` | Yes | Reproducible Ubuntu 24.04 dev container + tool provisioning scripts |
| `official_firmware/` | Ignored | Official Panasonic firmware packages (**strictly read-only**) |
| `output/` | Ignored | Decrypted partitions (`output/decrypted/`), camera RAM/flash dumps, `output/qemu/` & `output/custom_v27/`/`output/custom_v28/` artifacts |
| `tools_re/` | Ignored | Local QEMU 8.2.2 source/build tree and Ghidra 12.2 headless installation |

---

## Hard Constraints

- **Never modify** `official_firmware/` or `output/decrypted/`.
- Keep `qemu/pvc03v.c` and `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` **byte-for-byte identical** (`cmp` returns 0).
- **Never flash** `loader1/2/3`, `eep_*`, `dram_sleep`, or `usbcharge`; keep custom versions `< 2.90` and follow [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md).
- Commit locally only; do not push large binary artifacts (`output/`, `official_firmware/`, `tools_re/` are gitignored).

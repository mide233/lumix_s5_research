# Luminol — Panasonic LUMIX DC-S5 Custom Firmware, SD Modloader & QEMU `pvc03v`

End-to-end firmware research, QEMU emulation, and custom firmware platform for the **Panasonic LUMIX DC-S5** (SoC `panasonic,pvc03v`, 4× Cortex-A7, stock V2.90):

- **Luminol Resident SD Modloader (`Ver.2.0`, real-hardware accepted @ `main 104d994`; repo HEAD Phase 6+ hardened)**: 1,382-byte green-zone resident stub (`0x06351000`, `data=0, bss=0`, NAND-reloaded `once_flag` latch at `0x06351FF0` surviving `dram_sleep`/full power-off) hooked into normal-mode SD mount (`0x0646F8DC` / `0x0646FE98`). Automatically loads & executes `a:\LUMINOL.BIN` (fallback `b:\LUMINOL.BIN`) on boot — **zero USB, zero re-flashing**. Repo HEAD ships the 5-feature Phase 5+6 Control Center (`output/luminol/LUMINOL.BIN`, 34,348 B, `CRC32=0xbcb63544`: translucent menu wallpaper with on-demand 6-site hook restore, 28-slot custom WAV SFX, 6K/5.9K/unlimited spec unlocker, real-time 3D LUT direct output, 8 MiB memory diagnostics, safe `RAM ONLY` default + 512 B `EEP LITE` A/B commit-lite). Hold **`Q.MENU`** or remove the SD card for instant stock behavior. See [`luminol/README.md`](luminol/README.md) and [`notes/SD_MODLOADER_PLAN.md`](notes/SD_MODLOADER_PLAN.md).
- **4-Channel Anti-Brick & Official Rollback Framework**: 4-byte Plan B official-menu update unlock (`0x068C70A4`, mandatory CRC32 + SHA-256), 100% stock `S5___V29.bin` ECDSA-P256 rollback, Service Mode USB (`Single + AF-ON + PLAY`), and real-hardware verified **Channel 4 early-boot emergency SD blind-flash** (`Self-Timer + AF-ON + PLAY + MC801.upd`). See [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md).
- **Full-System QEMU `pvc03v` Emulator**: Boots the unmodified official chain (`loader1 -> loader2 -> image3 -> program`) + 567 NAND resource blocks, DMP SMAPH-H OpenVG GPU rendering, hardware ADC/GPIO button matrix, real PL022 SSP + SSP3 RTC peer, five I2C error controllers, out-of-band service channel (`PVC03V_SVC=1`), audio DMA WAV capture, and NAND write/cold-boot support. See [`qemu/README.md`](qemu/README.md), [`notes/QEMU.md`](notes/QEMU.md) & [`notes/QEMU_COMPARISON.md`](notes/QEMU_COMPARISON.md).
- **Complete V2.90 Decryption & Reconstructed Reference Source**: 5-round AES-128-CBC key recovered, all 48 partitions decrypted and SHA-verified, and 14-module reference C source tree in [`src/`](src/README.md).

---

## Quick Start

### 1. Build & Test Luminol (`LUMINOL.BIN` + Stub + QEMU 3-Gate Acceptance)
```sh
make module                 # clean rebuild, zero warnings, BSS red line
make doctor                 # static preflight; must PASS before QEMU
make repro                  # minimal P6 hypothesis probe (default iteration)
make test-commit-lite       # 512 B commit-lite vs RAM ONLY NAND trace proof
make test-phase5            # canonical Phase 5 suite (+ wallpaper hook restore)
make test-phase6            # canonical Phase 6 suite (after minimal repro)
make test-qemu              # full canonical: phase2 -> menu -> phase5 -> phase6
# Copy output/luminol/LUMINOL.BIN to SD card root -> cold boot S5 (pull/reinsert battery)
```
`make test-qemu` is not an iteration loop; it stops on first failure and writes a
failure bundle under `/tmp/luminol_failures/`. See
[`notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md`](notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md)
for the layered workflow, time budget, harness protocols, and real-hardware retest checklist.

### 2. Build & Run QEMU `pvc03v`
```sh
./qemu/build_qemu.sh                               # -> tools_re/qemu-build/qemu-system-arm
PVC03V_VNC=:1 ./qemu/run_full.sh /tmp/s5.uart      # interactive UI (QMP @ /tmp/pvc03v.qmp)
./tools/s5_qemu_run.py --tag ui --seconds 45 --env PVC03V_DMP_TRACE=1
```

---

## Onboarding Guide (Humans & AI Agents)

Read in this order for full context with zero guesswork:

1. [`HANDOFF.md`](HANDOFF.md) — Current verified camera & repo state, key addresses, build/test commands.
2. [`luminol/README.md`](luminol/README.md) & [`notes/SD_MODLOADER_PLAN.md`](notes/SD_MODLOADER_PLAN.md) — **Luminol SD modloader SDK, ABI (`luminol/include/luminol_api.h`), Phase 4 Control Center**.
3. [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md) — **Mandatory safety & recovery manual** (4-tier failure boundary, 4 recovery channels, 5 anti-brick rules).
4. [`notes/INDEX.md`](notes/INDEX.md) — Complete document, dump, and address map.
5. [`notes/VERIFIED_FACTS.md`](notes/VERIFIED_FACTS.md) — Hardware-verified facts ledger (authoritative on any conflict).
6. [`notes/QEMU.md`](notes/QEMU.md), [`notes/QEMU_COMPARISON.md`](notes/QEMU_COMPARISON.md) & [`src/README.md`](src/README.md) — QEMU `pvc03v` architecture, comparison decisions, and 14-module reconstructed firmware source tree.
7. [`.devcontainer/README.md`](.devcontainer/README.md) — Reproducible Ubuntu 24.04 dev container, USB 2.0 passthrough, and `provision-re-tools.sh`.

---

## Workspace Layout

| Path | Tracked | Contents |
|---|---|---|
| `luminol/` | Yes | **Luminol firmware (`firmware/` 1,382 B stub + dryrun), public SDK (`include/` `luminol_api.h` + `luminol_cfg.h`), and SD modules (`mod/` `mod_luminol_menu.c`, `mod_hello.c`)** |
| `qemu/` | Yes | `pvc03v.c` machine model, QEMU 8.2.2 patches, flash builders, runners, `screen.py`, `keys.py` |
| `tools/` | Yes | `mk_luminol.py`, `mk_custom_upd.py`, `luminol_qemu_test.py`, `luminol_dryrun_ctrl.py`, QEMU runners, Service-USB/QEMU clients ([`tools/README.md`](tools/README.md)) |
| `notes/` | Yes | Structured technical documentation & RE records ([`notes/INDEX.md`](notes/INDEX.md)) |
| `src/` | Yes | Reconstructed C reference source across 14 firmware subsystems ([`src/README.md`](src/README.md)) |
| `payloads/` | Yes | Legacy Service-USB RAM diagnostic & staged-updater ARM Thumb payloads (`s5_res_dump.c`, `s5_upd_{dryrun,flash}.c`) |
| `analysis/` | Yes | Structured JSON datasets (`partitions.json`, `psm_type_table.json`) & UPD parser (`upd_parse.py`) |
| `.devcontainer/` | Yes | Reproducible dev container + heavy RE tool provisioning |
| `official_firmware/` | Ignored | Official Panasonic firmware packages (**strictly read-only**) |
| `output/` | Ignored | Decrypted partitions (`output/decrypted/`), camera dumps, `output/qemu/`, `output/luminol/` |
| `tools_re/` | Ignored | Local QEMU 8.2.2 source/build tree and Ghidra 12.2 installation |

---

## Hard Constraints

- **Never modify** `official_firmware/` or `output/decrypted/`.
- Keep `qemu/pvc03v.c` and `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` **byte-for-byte identical** (`cmp` returns 0).
- **Never flash** `loader1/2/3`, `eep_*`, `dram_sleep`, or `usbcharge`; keep custom versions `< 2.90` and follow [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md).
- Commit locally only unless explicitly requested; never track large binary dumps.

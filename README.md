# Lumix DC-S5 Firmware Research, Reference Source & QEMU `pvc03v` Lab

End-to-end firmware reverse-engineering repository, reconstructed C reference source, hardware forensics archive, and full-system **QEMU `pvc03v`** emulator for the **Panasonic LUMIX DC-S5** (`MC801`, SoC `panasonic,pvc03v`, 4× Cortex-A7, stock V2.90).

> **Official Production Custom Firmware & Plugin DevKit**:
> Active firmware/plugin development lives exclusively in **[`LumiMod/Luminol`](https://github.com/LumiMod/Luminol)** (locally checked out at gitignored `playground/Luminol/`, hardened & real-HW verified on `fix/hw-audit-hardening` atop `main @ 745de37`):
> - **ABI v3 3-Layer Hot-Pluggable DevKit**: **Safe-Updater v2.1** (`0x070F8000`, 48-partition matrix + **55 runtime redlines**) + unified **`S5___V29_DEVKIT_NET.bin`** base (`[03] program` + `[30] rootfs1`, 46/48 stock) + Stage-1 (`0x070FA000`) + SD Core `A:\S5_DK.BIN` (`dram_sleep` pure-RAM teardown, zero-NAND SD A/B KV) + **18 `.s5p` plugins** (`lut17`, `v_patch`, `sfx`, `menu_bg`, `cinhud`, `wfm`, `dualiso`, `flash`, `shutoff`, `burst`, `cn_lang`, `hdrgm`, `spktr`, `lumixlab`, `netssh`, `lidareye`, `sd_fix`, `neontst`)
> - **3-Tier Hybrid Memory & Wireless Stack**: `1,012 KiB` 3-segment plugin arena + Core-managed `16 MiB` Bank-0 Cached DRAM heap (`0x067E2E80`, `4.53 MiB` `07_postboot3` fallback + `384 KiB` `s5_net` SHM) + Core-3 `s5netd` + `s5_sae.ko` (WPA3-SAE / 802.11w MFP / 5 GHz VHT80) + direct `/dev/stpbt` BLE GATT + ICC Ch2 (`0xC002`) bridge
> - **USB-C PTP DevLink & Native OpenVG UI**: `09_postboot5 @ 0x07F6943E` hot-reload/file-sync CLI, native `05_postboot1` FDL vector font (`20,902` CJK glyphs), and **20 L2 + 2 L3 automated QEMU suites**.
>
> **Role of this repository**: Pure low-level DC-S5 V2.90 reverse-engineering reference library, reconstructed C source (`src/`), read-only forensics archive (`output/`), and shared full-system **QEMU `pvc03v`** lab. All legacy Luminol v1 prototype code and temporary experiment harnesses have been cleaned out.

---

## Core Assets

- **Full-System QEMU `pvc03v` Emulator**: Boots the unmodified official chain (`loader1 -> loader2 -> image3 -> program`) + 567 NAND resource blocks, DMP SMAPH-H OpenVG GPU rendering, hardware ADC/GPIO button matrix, PL022 SSP + SSP3 RTC peer, five I2C error controllers, out-of-band service channel (`PVC03V_SVC=1`), audio DMA WAV capture, and NAND write/cold-boot support. See [`qemu/README.md`](qemu/README.md).
- **Complete V2.90 Decryption & Reconstructed Reference Source**: 5-round AES-128-CBC key recovered, all 48 partitions decrypted and SHA-verified, and 14-module reference C source tree in [`src/`](src/README.md).
- **Full-Stack Takeover-Grade Firmware & Hardware Reference Suite (`notes/`, 17 docs)**: 8 comprehensive binary-verified engineering manuals covering every corner of the camera — SoC hardware/MMU/448-IRQ/MMIO ([`notes/SOC_HARDWARE_AND_MMIO_MANUAL.md`](notes/SOC_HARDWARE_AND_MMIO_MANUAL.md)), ThreadX SMP + μITRON + all 287 tasks + allocators + SGI-14 ICC ([`notes/RTOS_KERNEL_TASKS_AND_IPC.md`](notes/RTOS_KERNEL_TASKS_AND_IPC.md)), uncompressed `postboot1/3/5` + imaging/video/MSHUT/flash ([`notes/POSTBOOT_IMAGING_VIDEO_LENS.md`](notes/POSTBOOT_IMAGING_VIDEO_LENS.md)), 126-symbol GPU/OSD/audio/VFS64/64-opcode PTP/Core-3 Linux ([`notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md`](notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md)), live camera telemetry/exposure/thermal/OSDMSG/touchscreen ([`notes/CAMERA_STATE_TELEMETRY_AND_TOUCH.md`](notes/CAMERA_STATE_TELEMETRY_AND_TOUCH.md)), L-Mount `0x090C5D30`/focus & aperture motor APIs/IBIS/XM4 real-time detection boxes ([`notes/LENS_AF_MOTOR_AND_XM4_BOXES.md`](notes/LENS_AF_MOTOR_AND_XM4_BOXES.md)), IMX410 24 modes/ISP registers/RAW/96MP `HandHeldModeSW`/Live View YUV/audio meters ([`notes/SENSOR_ISP_RAW_AND_LIVEVIEW.md`](notes/SENSOR_ISP_RAW_AND_LIVEVIEW.md)), and CDNN 117/97-layer spec/`usbcharge`↔`UART2` 19-cmd protocol/dual-core `0x7B`/`DYC0` ([`notes/COPROC_CDNN_USBCHARGE_AND_FORMATS.md`](notes/COPROC_CDNN_USBCHARGE_AND_FORMATS.md)) — plus a 49-item cross-repository errata ledger ([`notes/ERRATA_AND_CROSS_AUDIT.md`](notes/ERRATA_AND_CROSS_AUDIT.md)), LUMIX Lab v3.1.0 Android APK RE environment & Geotagging/GPS-EXIF manual ([`notes/LUMIX_LAB_GEOTAGGING_ANALYSIS.md`](notes/LUMIX_LAB_GEOTAGGING_ANALYSIS.md)), verified facts, NAND/FTL, official persistence, RE notes, 48-partition catalog, and 4-channel brick recovery.
- **Service-USB & Offline RE Tooling**: Camera diagnostics, volatile RAM probes, 5-round AES verifier, and QEMU runners in [`tools/`](tools/README.md).

---

## Quick Start

```sh
# 1. Static research repo health & doc integrity check (< 1 s)
make doctor
make docs-check

# 2. Build & run full-system QEMU pvc03v (shared with playground/Luminol)
./qemu/build_qemu.sh                               # -> tools_re/qemu-build/qemu-system-arm
make qemu-smoke                                    # 45 s full-chain UI boot smoke test
PVC03V_VNC=:1 ./qemu/run_full.sh /tmp/s5.uart      # interactive UI (QMP @ /tmp/pvc03v.qmp)
make test-svc                                      # QEMU out-of-band service channel self-test
make lab-setup                                     # Provision JADX & decompile LUMIX Lab APK into output/lumix_lab/
```

---

## Onboarding Guide (Humans & AI Agents)

**Start with [`START_HERE.md`](START_HERE.md)** — single onboarding card with role split, hard constraints, synced baseline, RE backlog, and *task → doc § routing*.

| Need | Go to |
|---|---|
| Official Luminol firmware / DevKit / `.s5p` plugin dev | [`LumiMod/Luminol`](https://github.com/LumiMod/Luminol) (local `playground/Luminol/`) |
| Authoritative hardware & firmware verified facts | [`notes/VERIFIED_FACTS.md`](notes/VERIFIED_FACTS.md) |
| Complete 17-doc index & quick address reference | [`notes/INDEX.md`](notes/INDEX.md) |
| LUMIX Lab v3.1.0 Android RE env & Geotagging / S5 GPS-EXIF | [`notes/LUMIX_LAB_GEOTAGGING_ANALYSIS.md`](notes/LUMIX_LAB_GEOTAGGING_ANALYSIS.md) |
| Flashing boundaries & 4-channel brick recovery | [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md) |
| Dev container / Ghidra / QEMU provisioning | [`.devcontainer/README.md`](.devcontainer/README.md) |

---

## Workspace Layout

| Path | Tracked | Contents |
|---|---|---|
| `qemu/` | Yes | `pvc03v.c` machine model (synced byte-for-byte with `tools_re` & `Luminol`), QEMU 8.2.2 patches, flash builders, runners, `screen.py`, `keys.py` |
| `src/` | Yes | Reconstructed C reference source across 14 firmware subsystems ([`src/README.md`](src/README.md)) |
| `notes/` | Yes | 17 RE knowledge-base documents & takeover-grade engineering manuals ([`notes/INDEX.md`](notes/INDEX.md)) |
| `tools/` | Yes | `research_doctor.py`, `check_docs.py`, QEMU runners, Service-USB diagnostics, AES verifier ([`tools/README.md`](tools/README.md)) |
| `analysis/` | Yes | Structured JSON datasets (`partitions.json`, `psm_type_table.json`) & UPD parser (`upd_parse.py`) |
| `payloads/` | Yes | Historical NAND resource-partition dumper (`s5_res_dump.c`, `payload_86370000.ld`) |
| `.devcontainer/` | Yes | Reproducible dev container + RE tool provisioning |
| `playground/` | Ignored | External checkouts — includes official production repo `playground/Luminol/` (`LumiMod/Luminol`) |
| `official_firmware/` | Ignored | Official Panasonic firmware packages (**strictly read-only**) |
| `output/` | Ignored | Decrypted partitions (`output/decrypted/`), **irreplaceable real-camera RAM/NAND dumps**, `output/qemu/`, and `output/lumix_lab/` (LUMIX Lab APK + JADX decomp) |
| `tools_re/` | Ignored | Local QEMU 8.2.2 source/build tree, JADX (`tools_re/jadx/` via `make lab-setup`), and optional Ghidra (`reinstall_ghidra.sh`) |

---

## Hard Constraints

- **Never modify** `official_firmware/` or `output/decrypted/`; **never delete** unique real-camera dumps under `output/`.
- Keep `qemu/pvc03v.c` and `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` **byte-for-byte identical** (`make doctor` enforces this).
- **Never flash** `loader1/2/3`, `eep_*`, `dram_sleep`, or `usbcharge`; follow [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md).
- Commit locally only unless explicitly requested; never track large binary dumps.

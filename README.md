# Lumix DC-S5 Firmware Research, Reference Source & QEMU `pvc03v` Lab

End-to-end firmware reverse-engineering repository, reconstructed C reference source, hardware forensics archive, and full-system **QEMU `pvc03v`** emulator for the **Panasonic LUMIX DC-S5** (`MC801`, SoC `panasonic,pvc03v`, 4× Cortex-A7, stock V2.90).

> **Official Production Custom Firmware & Plugin DevKit**:
> Active firmware/plugin development lives exclusively in **[`LumiMod/Luminol`](https://github.com/LumiMod/Luminol)** (locally checked out at gitignored `playground/Luminol/`, milestone accepted & synced @ `main cfb5296`):
> - **ABI v3 3-Layer Hot-Pluggable DevKit**: **Safe-Updater v2.1** (`0x070F8000`, 48-partition matrix + 49 runtime redlines) + Stage-1 (`0x070FA000`) + SD Core `A:\S5_DK.BIN` (`106 ms` fastboot, `dram_sleep` pure-RAM teardown, zero-NAND SD A/B KV) + **16 `.s5p` plugins** (`lut17`, `v_patch`, `sfx`, `menu_bg`, `cinhud`, `wfm`, `dualiso`, `flash`, `shutoff`, `lumixlab`, `netssh`, `lidareye`, `sd_fix`, etc.)
> - **3-Tier Hybrid Memory & Wireless Stack**: `1,012 KiB` 3-segment plugin arena + Core-managed `16 MiB` Bank-0 Cached DRAM heap (`0x067E2E80`, `4.53 MiB` `07_postboot3` fallback + `384 KiB` `s5_net` SHM) + Core-3 `s5_sae.ko` (WPA3-SAE / 802.11w MFP / 5 GHz VHT80) + direct `/dev/stpbt` BLE GATT + ICC Ch2 (`0xC002`) bridge
> - **USB-C PTP DevLink & Native OpenVG UI**: `09_postboot5 @ 0x07F6943E` hot-reload/file-sync CLI, native `05_postboot1` FDL vector font (`20,902` CJK glyphs), and 16 L2 + 2 L3 automated QEMU suites.
>
> **Role of this repository**: Pure low-level DC-S5 V2.90 reverse-engineering reference library, reconstructed C source (`src/`), read-only forensics archive (`output/`), and shared full-system **QEMU `pvc03v`** lab. All legacy Luminol v1 prototype code and temporary experiment harnesses have been cleaned out.

---

## Core Assets

- **Full-System QEMU `pvc03v` Emulator**: Boots the unmodified official chain (`loader1 -> loader2 -> image3 -> program`) + 567 NAND resource blocks, DMP SMAPH-H OpenVG GPU rendering, hardware ADC/GPIO button matrix, PL022 SSP + SSP3 RTC peer, five I2C error controllers, out-of-band service channel (`PVC03V_SVC=1`), audio DMA WAV capture, and NAND write/cold-boot support. See [`qemu/README.md`](qemu/README.md), [`notes/QEMU.md`](notes/QEMU.md), and [`notes/QEMU_HW_MODEL_FACTS.md`](notes/QEMU_HW_MODEL_FACTS.md).
- **Complete V2.90 Decryption & Reconstructed Reference Source**: 5-round AES-128-CBC key recovered, all 48 partitions decrypted and SHA-verified, and 14-module reference C source tree in [`src/`](src/README.md).
- **Lean Verified Knowledge Base (`notes/`, 10 focused docs)**: Real-hardware verified facts ([`notes/VERIFIED_FACTS.md`](notes/VERIFIED_FACTS.md), synced through `LumiMod/Luminol` `main @ cfb5296` with §14 errata), subsystem knowledge map ([`notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md`](notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md)), NAND/FTL internals ([`notes/NAND_CONTROLLER_AND_LAYOUT.md`](notes/NAND_CONTROLLER_AND_LAYOUT.md)), official persistence ([`notes/OFFICIAL_SETTINGS_PERSISTENCE.md`](notes/OFFICIAL_SETTINGS_PERSISTENCE.md)), consolidated RE notes ([`notes/RE_SUBSYSTEMS.md`](notes/RE_SUBSYSTEMS.md)), and 4-channel brick recovery manual ([`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md)).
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
```

---

## Onboarding Guide (Humans & AI Agents)

**Start with [`START_HERE.md`](START_HERE.md)** — single onboarding card with role split, hard constraints, synced baseline, RE backlog, and *task → doc § routing*.

| Need | Go to |
|---|---|
| Official Luminol firmware / DevKit / `.s5p` plugin dev | [`LumiMod/Luminol`](https://github.com/LumiMod/Luminol) (local `playground/Luminol/`) |
| Authoritative hardware & firmware verified facts | [`notes/VERIFIED_FACTS.md`](notes/VERIFIED_FACTS.md) |
| Complete 10-doc index & quick address reference | [`notes/INDEX.md`](notes/INDEX.md) |
| Flashing boundaries & 4-channel brick recovery | [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md) |
| Dev container / Ghidra / QEMU provisioning | [`.devcontainer/README.md`](.devcontainer/README.md) |

---

## Workspace Layout

| Path | Tracked | Contents |
|---|---|---|
| `qemu/` | Yes | `pvc03v.c` machine model (synced byte-for-byte with `tools_re` & `Luminol`), QEMU 8.2.2 patches, flash builders, runners, `screen.py`, `keys.py` |
| `src/` | Yes | Reconstructed C reference source across 14 firmware subsystems ([`src/README.md`](src/README.md)) |
| `notes/` | Yes | 10 focused RE knowledge-base documents ([`notes/INDEX.md`](notes/INDEX.md)) |
| `tools/` | Yes | `research_doctor.py`, `check_docs.py`, QEMU runners, Service-USB diagnostics, AES verifier ([`tools/README.md`](tools/README.md)) |
| `analysis/` | Yes | Structured JSON datasets (`partitions.json`, `psm_type_table.json`) & UPD parser (`upd_parse.py`) |
| `payloads/` | Yes | Historical NAND resource-partition dumper (`s5_res_dump.c`, `payload_86370000.ld`) |
| `.devcontainer/` | Yes | Reproducible dev container + RE tool provisioning |
| `playground/` | Ignored | External checkouts — includes official production repo `playground/Luminol/` (`LumiMod/Luminol`) |
| `official_firmware/` | Ignored | Official Panasonic firmware packages (**strictly read-only**) |
| `output/` | Ignored | Decrypted partitions (`output/decrypted/`), **irreplaceable real-camera RAM/NAND dumps**, `output/qemu/` |
| `tools_re/` | Ignored | Local QEMU 8.2.2 source/build tree (and optional Ghidra installation via `reinstall_ghidra.sh`) |

---

## Hard Constraints

- **Never modify** `official_firmware/` or `output/decrypted/`; **never delete** unique real-camera dumps under `output/`.
- Keep `qemu/pvc03v.c` and `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` **byte-for-byte identical** (`make doctor` enforces this).
- **Never flash** `loader1/2/3`, `eep_*`, `dram_sleep`, or `usbcharge`; follow [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md).
- Commit locally only unless explicitly requested; never track large binary dumps.

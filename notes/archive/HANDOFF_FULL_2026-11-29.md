> **归档**:`HANDOFF.md` 在 2026-11-29 精简前的完整版本(逐字保留)。当前交接见仓库根 [`HANDOFF.md`](../../HANDOFF.md)。

# LUMIX DC-S5 Firmware Research, QEMU `pvc03v` & Custom Firmware — handoff (2026-11-29)

> Entry point: `README.md` | Full docs map: `notes/INDEX.md` | Safety & recovery: `notes/RECOVERY_AND_SAFETY.md` | Tool catalog: `tools/README.md` | Dev container & tools: `.devcontainer/README.md`

## Goal
1. Run the official Panasonic LUMIX DC-S5 firmware end-to-end in the local QEMU machine
   `pvc03v` with normal official UI/OSD composition, menus, playback, and hardware button input.
2. Build a safe, repeatable, QEMU-verified custom firmware workflow with official-menu
   flashing and guaranteed rollback to stock V2.90, while keeping official firmware
   binaries unmodified.

**Status: BOTH MILESTONES ACHIEVED & VERIFIED ON REAL HARDWARE (2026-11-27); repo HEAD Phase 6 QEMU-verified (2026-11-29).**

## Current state (repo HEAD 2026-11-29; real-hardware install still Phase 4 @ 2026-11-27)

### Real-hardware Baseline (current `main`; hardware acceptance at `104d994` — 100% ACCEPTED ON REAL S5, 2026-11-27)
- **Official-Menu Custom Firmware Flashing Unlocked (Plan B)**:
  - Audited all 48 decrypted partitions and boot chain: both ECDSA-P256 public keys (`0x06F53722`,
    `0x06F537C0`) and `s5_upd_verify_full` (`0x068C6DFA`) exist **exclusively in `program.bin`**.
  - Implemented a 4-byte Plan B patch (`program.bin @ 0x6470A4` / `VA 0x068C70A4`: `99f86800 -> f8e700bf`,
    i.e., `b #0x068c7098; nop`) that accepts `payload[0]==0` unsigned containers while enforcing
    full CRC32 + per-partition SHA-256 (`verify_enabled=1`) and preserving 100% untouched official
    `S5___V29.bin` ECDSA-P256 rollback.
  - Verified all 3 crypto cases in QEMU (`strict=1, skip_sw=0`), installed Plan B via staged Service-USB
    payloads (`payloads/s5_upd_{dryrun,flash}.c`, `tools/s5_stage_ctrl.py`, high-DDR window `0x28000000`),
    and verified official-menu zero-USB flashing (`S5___V28.bin` → `S5___V20_luminol.bin`).
  - Current real S5 state: permanently running **Luminol `Ver.2.0` (`0x0200`) + Plan B + menu marker `原神，启动!` + 1,382 B resident SD Modloader (`CRC32=0x3d402b2f`, `once_flag` latch at NAND-reloaded `0x06351FF0` surviving `dram_sleep`/full power-off)** + **Phase 4 Control Center（真机当前安装版：`mod_luminol_menu.c`，3,640 B `LUMINOL.BIN`；仓库 HEAD 已到 Phase 6+ 34,348 B，含 512 B `commit-lite` 与壁纸 6/6 hook 恢复，见下文）**,
    focus hook clean (`f0b591b00d460446`), boot chain (`loader1/2/3`, `image3`) and EEPROM (`eep_*`) 100% untouched,
    instant rollback via stock `official_firmware/S5___V29.bin` intact.
- **Recovery, Unbrick & Official Hidden Boot Matrix (`notes/RECOVERY_AND_SAFETY.md`) — ALL 4 CHANNELS REAL-HARDWARE VERIFIED**:
  - Proven that `loader1/2/3` and `image3` contain **zero SDHCI/USB/UART-console recovery paths** and no backup `program` slot; all software recovery lives in `program.bin`.
  - Real-hardware PCB GPIO & 5-position Left Drive Mode Dial (`0x88E21132`, `ADC Block 0 ch 1`) calibration (`0x7F080420` = **`AF-ON`**, `0x7F080050` = **`PLAY`**) decoded Panasonic's symmetric **`AF-ON + PLAY` × Left Drive Dial** trio at `0x063C8A58 -> 0x063C8BE2` (runs **before** `postboot`/`osdover`/GPU/Linux/UI):
    1. **Drive Dial `Single` (`670 -> 2`) + `AF-ON + PLAY`**: **Channel 3 — Service Mode USB** (`04da:2370`, `0x062B5C26 = 2`) — real-hardware verified.
    2. **Drive Dial `Self-Timer` (`0 -> 3`) + `AF-ON + PLAY` + SD card**: **Channel 4 — Early Emergency SD Blind-Flash** (`0x063CA7A6 -> s5_upd_main`, probes `a:\MC801e.upd`/`MC801.upd` then `b:\`, `min_ver = 0` completely bypasses body version gate, supports both stock `S5___V29.bin` renamed to `MC801.upd` and Plan B packages) — **verified both in QEMU (with 448 `osdover` pages zeroed / UI bricked) AND live on real S5** (30 s black screen + slow blue LED blink → auto-reboot, NAND FTL `L=215 -> P=353`; works even without battery pull).
    3. **Drive Dial `Burst II` (`319 -> 7`) + `AF-ON + PLAY` + SD card**: **L-Mount Lens Emergency Recovery Mode** (`0x08AA96F4 = 1` → `0x068C5646` bypasses `.lin` lens vendor/model check returning `0x33` and masks dead-lens AF/OIS errors).
  - Read `notes/RECOVERY_AND_SAFETY.md` before packing or flashing any future custom firmware (never include `loader1/2/3`, `eep_*`, `dram_sleep`, `usbcharge`; keep version `< 2.90`; pass QEMU boot + updater verification first).
  - Full log: `notes/CUSTOM_FW_AND_SD_EXPLORATION.md`; reusable repacker: `tools/mk_custom_upd.py`.
  - **🎉 Luminol Resident SD Modloader & Phase 4 Control Center — FULL REAL-HARDWARE ACCEPTANCE (`main`, hardware acceptance at `104d994`, 2026-11-27)**:
    - Separated `luminol/` cleanly into `luminol/firmware/` (stub, dryrun, `.upd` packager), `luminol/include/` (`luminol_api.h`, `luminol_cfg.h`), and `luminol/mod/` (`mod_luminol_menu.c`, `mod_hello.c`, `luminol_font8x8.h`).
    - **Stub (`luminol/firmware/luminol_stub.c`, 1,382 B, `data=0, bss=0` at immutable ROM cave `0x06351000`)**: Hooks normal-mode `vfs_mount` at `0x0646F8DC` / `0x0646FE98`. Moved `once_flag`/`mount_calls` latch to **NAND-reloaded `0x06351FF0`** (fixing the real-hardware discovery that `0x06370000` survives `dram_sleep`/full battery pull while `program.bin` code reloads from NAND). Packed in `output/luminol/S5___V20_luminol.bin` (`CRC32=0x3d402b2f`).
    - **Phase 4 Control Center（Phase 4 历史值，非仓库 HEAD；`luminol/mod/mod_luminol_menu.c`, 3,640 B `LUMINOL.BIN`, CRC32 `0x7f225f4c`）**: Hooks `OnlineManual_Enter` (`0x068A35A6`), renders crisp **960×640 `0xRRGGBBAA` top-down** UI directly to DMP double buffers (`0x8DA0A800`/`0x8DD0A800`), supports real S5 D-pad, `MENU/SET`, `Block 1 ch 6` `BACK`, and `0x7F081000` Power Switch immediate exit, applies live `Focus Beep Mute` (`0x06E35100`), and persists `luminol_cfg_t` (`"LMCF"` + IEEE CRC32) into unused official `eep_ow` sector `+0x1A000` (`0x062BA000..0x062BA1FD`, strictly preserving sentinel `0xDF19` at `0x062BA1FE`) via official `s5_eep_ow_commit_save()` (`0x068324CB` A/B NAND ping-pong).
    - **Verified end-to-end both in QEMU (`tools/luminol_menu_qemu_test.py` + `tools/luminol_qemu_test.py`) AND on real S5 hardware** (including full power-off / battery-pull cold boot reloading `LUMINOL.BIN` and retaining `eep_ow` settings). Post-merge QEMU smoke test PASS: `status=0x4c4d4f4b`, `mod_rc=0x20261127`, `eep_ow` CRC OK, sentinel `0xDF19`. Hold `Q.MENU` or remove SD card for instant stock behavior.

### ✅ Completed: Luminol Phase 6+ — 3D LUT Direct, `SD + AUTO` Zero-NAND Persistence, 512 B `commit-lite` & Wallpaper Hook Restore (2026-11-29)
- **Current build**: `output/luminol/LUMINOL.BIN` = **35,136 B** (payload 35,072 B + BSS 7,315 B, load `0x06374000`, `CRC32=0xa59c4734`, `__bss_end=0x0637E593 < 0x06380000`, margin **6,765 B**), zero warnings (`make doctor`: **28 PASS, 0 SKIP, 0 FAIL**). `luminol_cfg_t` remains 64 B v1 (`+0x20..+0x22` LUT fields); sentinel `0x062BA1FE == 0xDF19` preserved.
- **P0 #1 Fixed — Graceful Zero-NAND `SD + AUTO` + 512 B `commit-lite` Persistence (`mod_luminol_menu.c`, `ui_gfx.c/.h`, `luminol_cfg.h`, `luminol_api.h`)**:
  - Eliminated all calls to the 640 KiB official `0x068324CB` commit (which wrote `history` + `lens_hist @ 0x06360000..0x063B0000` and triggered real-HW reboots/freezes).
  - Verified in live QEMU that Panasonic's own official menu toggles (Timezone & Language + menu exit) perform **0 NAND PROGRAM / 0 NAND ERASE** (RAM shadow only, flushed on official shutdown `0x066BFE9A`), and fixed `ui_sd_open()`'s VFS `disp` bug (`disp=1 CREATE_ALWAYS` for writes, `disp=2 OPEN_EXISTING` for reads) + added `ui_sd_mkdir()` (`0x065C6CFD`, `prog==ram` verified).
  - Default `persist_mode = 2` (**`SD + AUTO`**): instant SD `\LUMINOL\LUMINOL.CFG` (fallback `\LUMINOL.CFG`) write + official RAM shadow A/B update (**0 direct NAND writes/erases**); `BACK` auto-saves to SD+RAM when dirty (never touches NAND), matching official menu ergonomics. Boot `cfg_load_best()` picks the highest-`save_count` valid v1 LMCF across SD & `eep_ow` and mirrors SD → RAM shadow.
  - Optional `RAM ONLY` (`persist_mode = 1`, 0 SD / 0 NAND) and explicit 512 B **`EEP LITE`** (`persist_mode = 0`, `FN_RAM_TO_FLASH 0x06809784` on ONLY `eep_ow` A/B page 208 `0x40DBA000`/`0x40DDA000`).
  - Verified in QEMU (`make test-commit-lite` → **`COMMIT_LITE_QEMU_TEST_PASS`**): `SD + AUTO` (no-SD & live Cortex-A7 in-RAM VFS mock + SD/EEP/corrupt-CRC precedence) = 0 PROGRAM / 0 ERASE; `RAM ONLY` = 0 SD / 0 NAND; `EEP LITE` = exact 128 PROGRAM / 2 ERASE on ONLY `L=109/110`. Details in [`notes/OFFICIAL_SETTINGS_PERSISTENCE.md`](notes/OFFICIAL_SETTINGS_PERSISTENCE.md).
- **P0 #2 Fixed — On-Demand Wallpaper Hooks & Complete 6-Site Restore (`feat_menu_bg.c/.h`, `mod_luminol_menu.c`)**:
  - Wallpaper hooks (`0x072895F8`, `0x0728962E`, `0x0728A3B8`, `0x07290378`, `0x07299282`, `0x072994D4`) are **no longer patched at boot when wallpaper is OFF**; all 6 postboot1 sites remain 100% stock until enabled/reloaded.
  - Added `feat_menu_bg_restore_hook(ctx)` restoring all 6 sites back to exact stock Thumb-2 halfwords on disable (and fixed the UI status text `PageComp (6/6 OK)`).
- **Phase 6 3D LUT Direct** ([`notes/LUMINOL_PHASE6_LUT_PLAN.md`](notes/LUMINOL_PHASE6_LUT_PLAN.md)): `.cube`/`.VLT` → 2,920 B `0x0001BEEF`; Fast 9×9×33 YUV, Lossless 9³ RGB, and B&W NV16 engines; `0x068243C0` `B.W` CDU hook + `0x066AE770` playback fix; per-slot snapshot/restore; 8-row Hub LUT sub-page.
- **P1 Fixed — Phase 2 Gate C (`tools/luminol_qemu_test.py`)**: Dynamically derives `mod_hello.elf` load address (`0x06374000`) and BSS size (`16 B`) and packs in memory so Gate C 7/7 passes without overwriting `output/luminol/LUMINOL.BIN`.
- **Workspace cleanup (2026-11-29)**: Archived 13 point-in-time experiment logs, closed audits, and superseded handoffs into [`notes/archive/`](notes/archive/README.md); consolidated operational workflow into [`notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md`](notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md); freed ~37 GB of stale `/tmp` probe files.
- **QEMU Verification Matrix (2026-11-29)**:
  - `make doctor`: **23 PASS / 1 SKIP / 0 FAIL** (`qemu/pvc03v.c` byte-identical to `tools_re`).
  - `make repro` (P6 minimal): **`MINIMAL_REPRO_PASS phase=p6`**.
  - `make test-commit-lite`: **`COMMIT_LITE_QEMU_TEST_PASS`** (RAM ONLY 0/0; EEP LITE 128 PROGRAM / 2 ERASE on `L=109/110` only).
  - `make test-phase5`: **PASS** (6/6 stock at boot → 6/6 patched on BG ON → wallpaper visible, Live View `(22,25,30)` clean → `feat_menu_bg_restore_hook()` returned 6 and verified 6/6 exact stock bytes).
  - `make test-menu`: **PASS** (FDL header 2,850 cyan px, eep CRC/sentinel `0xDF19`, live mute).
  - `make test-phase6`: **`PHASE6_LUT_TEST_PASS`** (byte-exact `.BEEF`, Fast/Lossless/BW pixel-exact vs oracle, skip conditions, thumb dedup, playback fix, all 5 slot sentinels + `0xDF19`, clean hook restore).
  - Phase 2 Gate C (`luminol_qemu_test.py`): **7/7 PASS** (note: Gate A diffs only on the `(825..946, 565..636)` button flipped right-side-up by `fa9b5a9` vs pre-flip `ui_normal_boot.png`).
- **Next steps (real hardware & P1/P2)**:
  1. Copy `output/luminol/LUMINOL.BIN` (34,348 B / `CRC32=0xbcb63544`) to SD root and run [`notes/REAL_HARDWARE_TEST_PLAN.md`](notes/REAL_HARDWARE_TEST_PLAN.md): verify Batch 1 `RAM ONLY` Save & Exit first, then single `EEP LITE` 512 B Save & Exit + cold reboot persistence check.
  2. Real-HW Batch 2/3 feature validation (wallpaper toggle ON/OFF, SFX, Spec Unlocker, MemDiag, 24 MP LUT timing).
  3. Optional P1/P2: block-level virtual SD in QEMU; real-HW NAND chip ID (`0x08AA6E33/34`) and remaining NAND unknowns in [`notes/NAND_CONTROLLER_AND_LAYOUT.md`](notes/NAND_CONTROLLER_AND_LAYOUT.md).

### Branch & workspace status (2026-11-27)
- `main` is the active product line; the official-style native-menu-tab experiment was abandoned.
- Kept from the experiment: QEMU offscreen texture V-flip (`fa9b5a9`) and corrected main-baseline docs (`82635f7`).
- Removed from the active tree: Phase 0 PoC (`mod_native_menu_poc.c`), `notes/NATIVE_MENU_TAB_PLAN.md`, experimental `mod_luminol_native_menu.c`, and all native-menu hooks/addresses. `LUMINOL.BIN` installs no native-menu code.
- The abandoned branch is preserved as tag `archive/native-menu-tab`; the working branch is `main`.

- **QEMU `pvc03v` Selective Fidelity Upgrade (merged from `qemu-fidelity` — 2026-11-27)**:
  - Audited all 12 commits of `qemu-fidelity` and selectively integrated only the clean, hardware-accurate, opt-in capabilities into `qemu/pvc03v.c` (synced to `tools_re/qemu-8.2.2/hw/arm/pvc03v.c`, 0-warning build):
    - **Out-of-band service channel (`PVC03V_SVC=1`)** + `tools/s5svc_qemu.py` + `tools/s5_svc_selftest.py` (`S5_SVC_BACKEND=qemu` works natively with `s5_status.py` and `s5_load_program.py`).
    - **Clean opt-in NAND write/erase/persistence** (`PVC03V_FLASH_ALLOW_WRITE=1`, `PVC03V_FLASH_SAVE`, `PVC03V_NAND_EXTEND=1`, factory `0x00` bad-block preservation) + **NAND boot-ROM preload** (`PVC03V_NAND_BOOT=1` / `--no-program-loader`).
    - **AVIO Audio DMA capture** (`PVC03V_AUDIO_CAPTURE` at `0x7C140600`), **Live View SMPTE test pattern** (`PVC03V_LIVEVIEW_TEST_PATTERN=1`), expanded input matrix (`ISO`, `Fn1`, `Fn5`, 4-way AF joystick), and **hardware-corrected virtual control panel** (`0x7F03E000`: Left Drive Dial on `b0 ch1`, Right Mode Dial on `b1 ch4`, battery, aux, power lever).
  - **Explicitly rejected** generic `TYPE_SYSBUS_SDHCI` (wrong register set vs real Panasonic SDHI at `0x7C300000`), fake NAND MMIO debug backdoors (`+0x70/+0x74/+0x78`), `PVC03V_NAND_OOR_OK`, hardcoded `59 ff 00 00` spare synthesis, synthetic CRC32C ECC, dead `CARD_DOOR` flag, and duplicate V2.7 packers.
  - All regressions PASS: normal UI boot (0 pixel diffs >10 outside battery icon), factory OSD self-test (`Plane A` byte-identical 2,949,120 B), `s5_svc_selftest.py` PASS, and NAND cold-boot + Live View test pattern PASS.

- **QEMU vs `playground/s5-emulator` full comparison (2026-11-27)**:
  - Audited the independent QEMU 9.2.4 `s5-rtos` machine (RTOS + Core-3 Linux, host OpenVG HLE, partial menu). Adopted only low-risk fidelity fixes: no Bank 1 low alias, real 7-channel PL022 SSP + SSP3 RTC/backup-register peer, five I2C generic-controller-error models, and SP804 one-shot LOAD rearm.
  - Rejected its host-side OpenVG HLE, Linux-only boot path, QEMU 9.2 migration, and “stop on unmodeled hardware” behavior; our DMP rasterizer and complete official chain remain the reference.
  - Kept `PVC03V_SSP_FWUART=1`, `PVC03V_BANK1_LOW_ALIAS=1`, and `PVC03V_I2C_NO_ERROR=1` as comparison/fallback switches. Remaining gaps: QOM/JSON state export, SDHI/virtual SD, full Core-3 Linux IPC, sensor/IPU frame injection.
  - Regressions PASS: normal UI (pixel-identical outside battery animation), factory OSD (`Plane A` byte-identical), Luminol Control Center + `eep_ow` (second run; test is menu-timing sensitive). Details: [`notes/QEMU_COMPARISON.md`](notes/QEMU_COMPARISON.md).

- **Luminol menu UI & official FDL firmware font (2026-11-27 — Phase 1 + Phase 2 COMPLETED & REGRESSION-VERIFIED)**:
  - **Phase 1 — Remove custom accent color (`46a54b0`)**: Fixed Luminol Cyan (`#38BDF8`), removed `Menu Accent Theme` row (`MENU_ITEM_COUNT` 7→6, Save & Exit index 6→5), kept `luminol_cfg_t.menu_theme` as a deprecated compatibility placeholder so existing v1 `LMCF`/`eep_ow` data stays valid and sentinel `0x062BA1FE == 0xDF19` is untouched.
  - **Phase 2 — Official FDL vector font (Plan A, `1eba971`)**: Integrated Panasonic's static global FDL context `*(void **)0x0B14BF4C` (`0x0AC0ECAC`), non-TLS global EGL context `0x065DAAB5`, and UTF-8 vector text APIs (`0x072A09B7` / `0x072A09F1` / `0x072A09BF` + `vgFinish` `0x065D92CB`), removing `luminol_font8x8.h`. Details in [`notes/LUMINOL_UI_FONT.md`](notes/LUMINOL_UI_FONT.md).

- **Luminol Phase 5 — 4 Major Runtime SD Features (2026-11-28 — IMPLEMENTED & QEMU END-TO-END VERIFIED)**:
  - Modularized `luminol/mod/` into 6 C modules (`mod_luminol_menu.c`, `ui_gfx.c`, `feat_menu_bg.c`, `feat_sfx.c`, `feat_spec_unlock.c`, `feat_mem_diag.c`), relocated `luminol_mod.ld` to **`0x06374000`** (240 KiB pure boot-zeroed RAM inside `WIN0`, cleanly above NAND Resource L=4 `0x0633E700..0x06372xxx`; zero Stub re-flash needed), expanded v1 64-byte `luminol_cfg_t` using former `reserved[]` (keeping `sizeof == 64`, `ver == 1`, sentinel `0x062BA1FE == 0xDF19`). Final `output/luminol/LUMINOL.BIN` = **23,116 B** (`CRC32=0xc0e1a907`, 0 warnings).
  - **Feature #1 — Official Menu Translucent Photo Wallpaper (`feat_menu_bg.c`)**: Built-in freestanding Baseline JPEG + 24/32-bit BMP decoder with Cover-crop into `0x8F400000` (`a:\LUMINOL\MENU_BG.JPG` / `MENU_BG.BMP`), live 150×100 thumbnail preview in UI, 3-site 4-byte Thumb-2 `BL eglSwapBuffers` hook (`0x07290378`, `0x07299282`, `0x072994D4` → `luminol_egl_swap_hook`), BG-Blend (preserves crisp white text, blue icons, yellow bar) + Uniform modes (15/25/35/50% opacity), strict Official Main Menu pixel-signature guard + `alpha=0xFE` corner anti-double-blend sentinel, verified zero bleed onto Live View.（Phase 6 已改为 page-compositor/present hook：`orig()` + `vgFinish()` 后 blend；三处 eglSwap 仅 pass-through；见本文 Phase 6 段与 `feat_menu_bg.c:920-924, 991-1091`。）
  - **Feature #2 — 28-Slot Custom Camera Sound Effects (`feat_sfx.c`)**: Fixed sound-table `0x06E35100` stride to real 32 bytes (`+0x14` PCM size), onboard RIFF/WAVE 16-bit mono/stereo downmix + linear resampler to 44.1 kHz mono s16le (max 3s), guarded 1 KiB-aligned `LMXTSLOT` + 2,048 B zero DMA tail allocator in `[0x8F000000, 0x8F800000)`, per-slot `LUMINOL\SFX\00.WAV..27.WAV` + `CUSTOM.WAV` fallback, live preview (`0x0647994D`), and lossless single/all stock restore. Verified in QEMU with `playground/focfx.wav` (`126,976 B` PCM + `LMXTSLOT` + 2 KiB zero tail).
  - **Feature #3 — Camera Photo/Video Spec Unlocker (`feat_spec_unlock.c`)**: 13-anchor 3-region verification (`rom_supported` 11 ROM anchors + `0x08A68C4C` NTSC MOV template + `0x08A6844C` live MOV table) + 19 volatile RAM halfword patches (`0x068261B6: 0x4628→0x2000` via `ctx->patch_u16` 4-core cache flush) unlocking **6K 3:2 Open Gate**, **5.9K 16:9**, and **unlimited recording time** with instant lossless stock restore & optional boot auto-unlock.
  - **Feature #4 — On-Camera Memory Diagnostics Viewer (`feat_mem_diag.c`)**: Read-only scan of all 8,192 × 1 KiB blocks in `[0x8F000000, 0x8F800000)`, visual segmented heatmap bar, KPI stats, live custom sound-slot tracker, scrollable merged runs table, and SD export (`a:\LUMINOL\MEM_DIAG.TXT`).
  - **Full QEMU Verification PASS**: `tools/luminol_phase5_qemu_test.py` (all 4 features + `eep_ow` v1 LMCF CRC + zero wallpaper bleed; screenshots in `output/qemu/p5_verify/`), `tools/luminol_menu_qemu_test.py`, 45s `tools/s5_qemu_run.py`, `PVC03V_OSD_SELFTEST=1` Plane A byte-identical, `qemu/pvc03v.c` unchanged. Details in [`notes/LUMINOL_PHASE5_PLAN.md`](notes/LUMINOL_PHASE5_PLAN.md).

- **DMP offscreen texture V-flip (`fa9b5a9`)**: `dmp_sample_tex()` applies `ty = tex_h - 1 - ty` because offscreen icon surfaces are rasterized top-down in DDR, so QEMU-rendered icons/thumbnails are right-side-up.

### Working & verified
1. **Full boot & 2 GiB DDR map (`qemu/pvc03v.c`, synced to `tools_re/qemu-8.2.2/hw/arm/pvc03v.c`, clean build)**:
   - Official chain `loader1 -> loader2 -> image3 -> program` + all 567 logical blocks
     in `output/qemu/flash_full.bin` boots cleanly to the RTOS and UI with zero faults.
   - `PVC03V_RAM_SIZE` raised from 512 MiB to the real **2 GiB** map (firmware table
     `0x06FF11B0`): Bank 0 `0x80000000..0xBFFFFFFF` (low alias `0x00000000..0x3FFFFFFF`),
     Bank 1 `0xC0000000..0xFFFFFFFF` (no low alias; the table marks it `0x0000dead`;
     `PVC03V_BANK1_LOW_ALIAS=1` restores the old `0x40000000..0x6FFFFFFF` mapping for
     comparison); NAND backing moved to `0x100000000ULL`. Eliminates the REC-mode YUV
     pool Data Abort at `0x06735ce2`.
   - **All 26 SP804 timer channels** wired to exact hardware GIC INTIDs `36..61`
     (`0x7F020000 + (ch/2)*0x1000 + (ch%2)*0x20`, table `0x06FF2A50` / IRQ map `0x06FF1240`)
     via 26 `TYPE_SP804` instances + 0x20 aliases. Sensor power-on sequencer (`ch=6`,
     INTID 42, `0x08AA7F18`) completes natively.
   - **AVIO VD IRQs (196, 230, 231, 232, 233) & Sensor/IPU SOF/EOF VD IRQs (192, 193)**
     (default ON, disable via `PVC03V_VD_IRQ=0` / `PVC03V_SENSOR_VD_IRQ=0`): 16 ms
     alternating half-frame pulses (~31 Hz full frame).
   - **Power lever GPIO (`0x7F081000`) & Main Battery ADC (`Block 0 ch 11`, `0x7F030040`)**:
     Power lever defaults ON (bit 4 clear, `PVC03V_POWER_OFF=1` turns off) and main battery
     voltage ADC Block 0 ch 11 returns `0x380` (896/1023, above the `0x35e` full threshold
     in table `0x06319100..0x06319140`). Previously ch 11 read `0` (below shutdown threshold
     `0x255`), triggering the battery-empty power-off coroutine (`0x066c1486(4)`) at ~6 s
     and locking out all hardware key input.
   - **Core-3 (Linux) & remote-RPC bring-up shims**:
     - `PVC03V_SKIP_SVC_WAIT=1` covers all four `0x810c`/`0x810e` RPC waits
       (`0x86786FCA`, `0x86786F48`, `0x8673C9E2`, `0x8673CB14`).
     - `PVC03V_LINUX_HS_STUB` (default ON, `=0` disables): reports Core-3 IPC ring
       offline (`0x868C3B14 = movs r0,#0; bx lr`), pre-arms Core-3 resume flag
       `*0x06F498F0` (`0x3F`), and triggers all 5 NAND resource-staging waves via
       `*0x06F498B4` (`0x1F`) so `TCB#253` (`0x06548f6a`) finishes loading banks 0..4
       and natively raises `*0x06F498B8 = 0x7FFFFFFF` to wake main UI controller `TCB#284`.

2. **Normal official LUMIX DC-S5 UI rendered end-to-end by DMP SMAPH-H GPU model**:
   - **DMP SMAPH-H OpenVG/2D GPU (`0x7C168000`, size `0x3000`, GIC IRQs 256/257/258)**
     (default ON, `PVC03V_DMP_GPU=0` disables, `PVC03V_DMP_TRACE=1` logs jobs):
     - Executes `cmd1` (geometry) + `cmd2` (shading/compositing) in trigger/kick lockstep
       (`0x007c=1` <-> `0x01a6=1`) with persistent GPU register files and 256-entry
       gradient ramp LUT (`0x016b`/`0x016c`), plus hardware surface fill on `irq surf`
       (`0x0010..0x001c`).
     - Supports all observed `cmd1` opcodes (`0x40` reg write w/ byte-enable mask,
       `0x28` MOVE_TO, `0x29` LINE_TO, `0x30` QUAD_TO, `0x31` 3-point CUBIC_TO from
       cursor, `0x33` 4-point CUBIC, `0x2a..0x2c` stroke meta), 24-bit float (`s1e7m16`,
       bias 63) matrices (`0x0040..0x0048`), fill and stroke modes, 2x vertical AA,
       hardware multi-rect scissor (`0x0115 bit 0` = `VG_SCISSORING`, `0x0100` = rect
       count up to 32 at `0x00c0..0x00ff`), solid/ARGB8888 texture/gradient paint
       (`0x0184`), SRC / SRC_OVER blending (`0x01a5 bit 0`), and mask-surface skipping
       (`0x01a0`/`0x0184 bit 8`).
     - Active OSD scanout (`pvc03v_osd_refresh`): tracks full-size (`>= 960x640`) DMP
       color buffers (`0x8DA0A800` / `0x8DD0A800`, 1024x768, active 960x640 3:2 viewport
       at OpenVG `y=128..768`, Y-flipped) without being clobbered by offscreen icon cache
       renders, while preserving Plane A (`0x8DC00000`, 1024x720) for `PVC03V_OSD_SELFTEST=1`.
   - **Visual evidence (saved in `output/qemu/`)**:
     - `ui_verified_boot.png`: crisp 960x640 first-boot **"请设置时区"** dialog + **"设置"**
       button + 5-bar full battery icon (`x=867..927, y=20..58`); 0 pixels outside the
       battery icon differ by >10 vs `ui_normal_boot.png`.
     - `ui_verified_timezone.png`: full blue world map (`Beijing / Hong Kong / Kuala Lumpur /
       Singapore`, `GMT + 8:00`, DST sun+clock icon, `设置`), verified shifting right to
       `Seoul / Tokyo (GMT + 9:00)` and advancing to `"请设置时钟"` / `"时钟设置"`.
     - `ui_verified_live_hud.png`: Live Shooting UI viewfinder HUD (`STD.`, `FINE L`, `P`,
       `10s` self-timer, `C2 P`, metering, `±0`, `ISO AUTO`, crossed-out dual SD slots
       `[2] > [1]`, `------`, 5-bar full battery).
     - `ui_verified_menu_setup.png`, `ui_verified_menu_photo.png`, `ui_verified_version.png`:
       full Main Menu (`其他`, `画质 1`: `STD.`, `3:2`, `FINE`, `L 24M`, `OFF`, `ON`;
       `版本显示`: `机身固件 Ver.2.9`, `镜头固件 -.-`) with zero ghosting and crisp category/sub-tab
       navigation across Setup, Custom, Video, and Photo menus.
     - `ui_verified_playback.png`: Playback mode (`p`) cleanly displaying `"无记忆卡"` with
       crossed-out SD slots `[1]` and `[2]` + 5-bar battery.

3. **Hardware ADC & GPIO camera button model (`PVC03V_HW_INPUT`, default ON)**:
   - Decoded and verified the complete 23-entry raw->cooked hardware key matrix
     (`0x08AA89E4`) and UI event dispatcher (`0x0663eb5a`), fixing the previously swapped
     `MENU/SET`, `DISP`, and rear D-pad mappings:
     - `0x7F082814` (raw `0x8000` -> cooked `0x10` -> `evt 7`) = **`KEY_CENTER` (`MENU/SET`, `enter`)**
     - `0x7F080050` (raw `0x0400` -> cooked `0x20` -> `evt 8`) = **`KEY_DISPLAY` (`d`)**
     - `0x7F08106C` (raw `0x0800` -> cooked `0x4000` -> `evt 0x19`) = **`KEY_Q_MENU` (`esc`)**
     - `0x7F08103C` (active-high, raw `0x0001` -> cooked `0x100` -> `evt 0`) = **`KEY_DELETE` (`back`)**
     - `Block 2 ch 0` rear D-pad: `0` = **`LEFT`** (`evt 3`), `184` = **`UP`** (`evt 5`),
       `387` = **`RIGHT`** (`evt 4`), `602` = **`DOWN`** (`evt 6`).
     - `Block 1 ch 6`: `0` = **`PLAY`** (`evt 9`, `p`), `850` = **`LCD_EVF`** (`evt 0xa`, `e`).
   - Updated `qemu/keys.py` default `--hold` to `1500` ms so debounced keys cross 3 polls
     at ~4 polls/sec out of the box.

4. **Regressions verified (2026-11-27)**:
   - `cmp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c`: **byte-identical (rc 0)**.
   - Normal UI boot (`tools/s5_qemu_run.py --tag ui --seconds 45 --env PVC03V_DMP_TRACE=1`):
     rc 0, 0 pixels outside the newly rendered 5-bar battery icon (`x=867..927, y=20..58`)
     differ by >10 vs `output/qemu/ui_normal_boot.png`.
   - Factory OSD self-test (`tools/s5_qemu_run.py --tag final --seconds 45 --env PVC03V_OSD_SELFTEST=1 --pmem 0x8DC00000:0x2D0000:planeA.bin`):
     Plane A (first 2,949,120 B) **byte-identical** to `output/qemu/osd_final_planeA.bin`,
     stderr 0, rc 0.
   - End-to-end interactive UI tour (boot -> Time Zone -> Clock Set -> Live View HUD ->
     Main Menu across Setup/Custom/Video/Photo/Version Display -> Playback): rc 0, stderr 0.

## Key hardware facts & addresses (newly verified, do not re-derive)

### DMP SMAPH-H OpenVG GPU (`0x7C168000`, size `0x3000`)
- IRQs: `INTID 256` (SPI 224) render done (`0x10D0`/`0x10E0`/`0x20F0` bit 0 -> `reg[0x34]=0x80000000`, ack `0x1020=0`), `INTID 257` (SPI 225) surf clear (`0x1C` -> `0x40000000`), `INTID 258` (SPI 226) 2D BitBLT (`0xC18` -> `0x04000000`).
- Command-list regs: `0x10D4` = cmd1 PA, `0x10DC` = cmd1 len (**8-byte units**), `0x10E4` = cmd2 PA, `0x10EC` = cmd2 len (**8-byte units**).
- `cmd1` opcodes (all boot, menu, and live-view passes clean):
  - `0x400<mask4><reg16>, val32` (8 B): register write with 4-bit byte-enable mask.
  - `0x28` (12 B): MOVE_TO `(f32 x, f32 y)`.
  - `0x29` (12 B): LINE_TO `(f32 x, f32 y)` (open vertical edge pairs for rects; centerline in stroke mode).
  - `0x30` (20 B): QUAD_TO `(cx, cy, x, y)`.
  - `0x31` (28 B): 3-point CUBIC_TO from current cursor `(x1,y1, x2,y2, x3,y3)` (curved glyphs & icons).
  - `0x33` (36 B): 4-point CUBIC `(x0,y0, x1,y1, x2,y2, x3,y3)` (round joins in stroke mode).
  - `0x2a`/`0x2b`/`0x2c` (12 B each): stroke tangent/close/miter metadata.
  - Key `cmd1` regs: `0x0040..0x0048` column-major 3x3 `f24` (`s1e7m16`, bias 63: `0x3f0000=1.0`), `0x0060` (`bit 1`=4xAA, `bit 8`=1 fill / 0 stroke), `0x0069` screen-space stroke half-width (`f24`), `0x007c=1` trigger, `0x0083` strip dims `(h_sub << 16) | w_sub`, `0x0084` signed Y shift, `0x0085` sync token.
- `cmd2` regs: `0x00a4` strip Y, `0x00a5` (`bit 8`=0 even-odd / 1 non-zero), `0x00a6` sync wait, `0x00c0..0x00ff` up to 32 scissor rects `(max<<16)|min`, `0x0100` scissor rect count (0..32), `0x0103..0x010b` gradient matrix (`f24`), `0x010c..0x0114` row-major texture UV matrix (`f24`), `0x0115` `VG_SCISSORING` enable (`bit 0`), `0x0152` `(tex_stride<<16)|h`, `0x0155` tex PA, `0x0158` `(tex_w<<16)|tex_h`, `0x016b`/`0x016c` 256-entry gradient LUT, `0x0184` paint mode (`8`=solid, `2`=texture, `0`=gradient; `bit 8`=mask target), `0x0185` solid ARGB, `0x01a0` blend mode & `bit 8`=mask target, `0x01a3` `(fb_h<<16)|fb_w` (`0x03000400` = 1024x768), `0x01a4` color buffer PA (`0x0da0a800`/`0x0dd0a800`), `0x01a5` dest-read / `SRC_OVER` blend enable (`bit 0`), `0x01a6=1` kick.
- Active LCD viewport inside 1024x768 OpenVG buffer: `x=0..960, y=128..768` (OpenVG Y=0 bottom; Y-flipped = top-left `960x640`).

### Hardware input, ADC, GPIO & Key Event Pipeline
- **ADC blocks** (`0x0659ED98`, channel table `0x070C87A4`):
  - Block 0 `0x7F030000` (ch 0..11, `+0x14..+0x40`): ch 1 (`+0x18`) = Mode Dial (`0x065439EA`, valid detents: `0`->3, `156`->4, `317`->7, `490`->0; `1023` is invalid -> "模式旋钮不在正确位置"); ch 5 (`+0x28`) = AF Joystick ladder (idle `1023`); ch 11 (`+0x40`) = Main battery voltage (`0x380` > `0x35e` full threshold; `< 0x255` triggers shutdown).
  - Block 1 `0x7F031000` (ch 20..26, `+0x14..+0x2C`): ch 1 (`+0x18`) = AF_AE_LOCK (`300`, idle `1023`); ch 4 (`+0x24`) = Drive/shutter dial (`0` valid); ch 6 (`+0x2C`) = PLAY (`0`) / LCD_EVF (`850`) / idle (`512`).
  - Block 2 `0x7F032000` (ch 27..30, `+0x14..+0x20`): ch 0 (`+0x14`) = Rear D-pad ladder (`0`=LEFT, `184`=UP, `387`=RIGHT, `602`=DOWN, idle `1023`); ch 3 (`+0x20`) = aux battery/temp (`1023`).
- **Exact hardware GPIO -> raw -> cooked key map** (table `0x08AA89E4` at `program.bin` `0xE4939C`; dispatcher `0x0663eb5a`):
  - `0x7F081000` bit 4 active-low: Power Lever (`0`=ON, `1`=OFF).
  - `0x7F082814` bit 4 active-low: raw `0x08000` -> cooked `0x00010` -> `evt 7` **`KEY_CENTER` (`MENU/SET`)**.
  - `0x7F080050` bit 4 active-low: raw `0x00400` -> cooked `0x00020` -> `evt 8` **`KEY_DISPLAY` (`DISP`)**.
  - `0x7F08106C` bit 4 active-low: raw `0x00800` -> cooked `0x04000` -> `evt 0x19` **`KEY_Q_MENU`**.
  - `0x7F08103C` bit 4 **active-high**: raw `0x00001` -> cooked `0x00100` -> `evt 0` **`KEY_DELETE` (BACK)**.
  - `0x7F081038` bit 4 active-low: raw `0x00002` -> cooked `0x00200` **`KEY_SHUTTER_HALF`**.
  - `0x7F080420` bit 4 active-low: raw `0x02000` -> cooked `0x00400` **`KEY_MOVIE`**.
  - `0x7F08101C` / `0x7F081018` / `0x7F082C3C` / `0x7F08104C`: active-low pull-ups (ISO / Fn5 / Fn1 / sw4c).
  - Sub-MCU SPI RAM cache `0x08AA0976`: idle `0xFFFF` (bit 8 = active-low lock/hold switch; bit 12 active-low -> raw `0x40` -> `KEY_SHUTTER_FULL`; bit 13 -> `KEY_WB`).
- **Key event pipeline**: `0x06544f76` -> `0x06544974` (`buf0` @ `0x08E20F74`) -> `0x06543fc8` (`buf1` @ `+0x58`, `buf2` @ `+0xB0`) -> `0x06543cfe` (allocates Pool 11, sends cmd `0x0011F001` to `dtq 0x115` `*0x06F49C64`) -> `TCB#284` (`uiTSK285`, `0x06475dd5`) -> `0x06475886` -> `0x06642d22` (frees Pool 11, dispatches to UI).
- **Resource staging -> UI wake chain**: `TCB#253` (`0x0654908f` -> `0x06548f6a`) waits on `*0x06F498B4` bits 0..4 (`0x1F`) to load NAND banks 0..4 (`0x07267000..0x07C00000`), then raises `*0x06F498B8 = 0x7FFFFFFF`, which wakes `TCB#284` at `0x066c14b2`. Never pre-arm `*0x06F498B8` directly (causes UDEF at `0x07b94de4` in C++ ctors `0x063b007c` before bank 4 is loaded); always trigger `*0x06F498B4 = 0x1F`.

## Build & run commands
- Sync & build:
  `cp /work/qemu/pvc03v.c /work/tools_re/qemu-8.2.2/hw/arm/pvc03v.c && cd /work/tools_re/qemu-build && ninja qemu-system-arm`
- Normal UI boot (with DMP trace):
  `tools/s5_qemu_run.py --tag ui --seconds 45 --env PVC03V_DMP_TRACE=1`
- Live interactive session (QMP for `./qemu/screen.py` & `./qemu/keys.py`):
  `./qemu/run_full.sh /tmp/s5.uart` (add `PVC03V_VNC=:1` for VNC; all required `BASE_ENV` switches and `/tmp/pvc03v.qmp` are enabled by default).
  Note: QEMU's single QMP socket accepts one client at a time; `qemu/keys.py` defaults to `--hold 1500` ms so debounced keys cross 3 polls at ~4 polls/sec.
- Factory OSD self-test regression:
  `tools/s5_qemu_run.py --tag final --seconds 45 --env PVC03V_OSD_SELFTEST=1`

## Constraints
- Never modify `official_firmware/` or `output/decrypted/`.
- Keep `qemu/pvc03v.c` and `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` byte-for-byte identical.
- Never flash `loader1/2/3`, `eep_*`, `dram_sleep`, or `usbcharge`; always keep custom firmware version `< 2.90` (`0x0270..0x028F`) and pass QEMU verification before touching real hardware (see `notes/RECOVERY_AND_SAFETY.md`).
- Commit locally only; never `git push`; no large binaries in git (`output/` and `tools_re/` are gitignored).
- Use neutral embedded/emulator engineering terminology.

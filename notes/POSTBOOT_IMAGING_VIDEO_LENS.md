# Panasonic LUMIX DC-S5 (MC801, V2.90) Postboot Modules & Core Imaging / Video / Lens / AF / IBIS / Shutter / Flash Technical Reference

> **Scope & Provenance**: 100% binary-verified reverse engineering of `postboot1`, `postboot3`, `postboot5`, and all core camera imaging, video, HDMI, L-Mount lens, AF, IBIS/OIS, mechanical shutter (`MSHUT`), and hotshoe flash subsystems of **Panasonic LUMIX DC-S5 (`MC801`, V2.90)**.  
> **Analyzed Binaries (Read-Only)**: `/work/output/decrypted/{program,postboot1,postboot2,postboot3,postboot4,postboot5,eep_fix,eep_adj,eep_ow_a}.bin` + cross-verified against `/work/notes/*.md`, `/work/playground/Luminol/docs/**`, `/work/playground/Luminol/registry/s5_v29.json`, and `/work/playground/Luminol/plugins/*.c`.  
> **Evidence Tags**: Every claim is explicitly tagged `[反汇编]` (static ARMv7/Thumb-2 disassembly & binary table extraction), `[真机转储]` (live camera RAM/NAND/MMIO dump or hardware telemetry corroborated in repo artifacts), or `[推测]` (engineering inference where runtime trace is absent).

---

## 1. Postboot Modules (`postboot1` / `postboot3` / `postboot5`) Loader & Complete Binary Maps

### 1.1 `LOAD` Container Specification & Boot Loader (`TID 254` → `0x06548F6A` → `0x06549440`) `[反汇编]`

All five postboot partitions (`postboot1..5`) are **100% uncompressed ARMv7 Thumb-2 statically-linked overlay modules** prefixed by a **28-byte `LOAD` header (`w0..w6`)**. They are loaded sequentially by **TID 254 (`0x0654908E`)**, which invokes `0x06548F6A(idx)` for `idx = 0..4`, reads NAND descriptors from the 5-entry table at **`0x06F52BB0`**, and validates/initializes each module via **`0x06549440(idx)`**:

| Offset | Field | Type | Exact Runtime Action in `0x06549440` `[反汇编]` |
| :--- | :--- | :--- | :--- |
| `+0x00` | `w0` (`magic`) | `u32` | Checked against `0x44414F4C` (`"LOAD"` LE) at `0x0654946C..0x06549472`; mismatch returns `0` (blocks Event 125 & deadlocks Ch.4 blind-flash). |
| `+0x04` | `w1` (`bss_start`) | `u32` | Translated via `0x066C1A64`, zero-filled word-by-word (`stm r4!, {0}`) up to `w2` (`0x06549478..0x06549490`). Equals `w4`. |
| `+0x08` | `w2` (`bss_end`) | `u32` | End address (exclusive) of `.bss` zero-init loop. |
| `+0x0C` | `w3` (`data_vma_start`) | `u32` | Translated via `0x066C1A64`; destination pointer for `.data` copy loop (`0x0654949A..0x065494A8`). |
| `+0x10` | `w4` (`data_vma_end`) | `u32` | End of `.data` VMA (`w4 == w1`, `w4 - w3 == w6 - w5`). |
| `+0x14` | `w5` (`data_lma_start`) | `u32` | Source start address in loaded postboot image for `.data` copy (**NOT an entry point!** — see §5 Errata #1). |
| `+0x18` | `w6` (`data_lma_end`) | `u32` | Source end address (exclusive) for `.data` copy; coincides **to the exact byte** with the last non-`0xFF` byte in every `postboot*.bin`! |

> **Critical Architectural Fact `[反汇编]`**: `0x06549440` **never branches into a `LOAD` header entry point**. After `.bss` zeroing and `.data` copying, it flushes D/I caches (`0x066C21B6`, `0x066C2226`) and returns `1`. Execution enters `postboot1/3/5` strictly via:
> 1. **Statically linked RTOS task entries** (`ctsk` literal pools in `03_program @ 0x063B1B88..0x063BA70C`),
> 2. **Direct Thumb-2 `BL`/`B.W` calls** from `03_program` (`10,896` unique targets into `postboot1`, `493` into `postboot3`), and
> 3. **Bidirectional Linker Long-Branch Veneer Islands** (chiefly `postboot1 @ 0x073111F0..0x07311E40`, `788` `b.w` stubs bridging `program` ↔ `postboot5` across the `±16 MiB` Thumb-2 `BL` limit).

#### Master Postboot Descriptor Table (`03_program @ 0x06F52BB0`, 16 B/entry) & Exact `LOAD` Header Geometry `[反汇编]`

| Slot | Partition | NAND SVA | Load VA (`dst`) | Alloc Size | `.text` Range | `.rodata` / Assets | `.data` LMA (`w5..w6`) | `.data` VMA (`w3..w4`) | `.bss` VMA (`w1..w2`) | Tail `0xFF` Cave |
| :---: | :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `0` | `postboot1` | `0x40000000` | `0x07267000` | `0x480000` (4.50 MiB) | `0x0726701C..0x073BB75E` (1.33 MiB) | `0x073BB760..0x075BDE4F` (2.01 MiB) | `0x075BDE50..0x07643E64` (`0x86014` B) | `0x0B147000..0x0B1CD014` | `0x0B1CD014..0x0B3C5434` (`0x1F8420` B) | `0x07643E64..0x076E7000` (`0xA319C` B / 652.4 KiB) |
| `1` | `postboot2` | `0x40480000` | `0x076E7000` | `0x020000` (128 KiB) | *(empty)* | *(empty)* | `0x076E701C..0x076E701C` (0 B) | `0x0B3C7000` (0 B) | `0x0B3C7000` (0 B) | `0x076E701C..0x07707000` (`0x1FFE4` B) |
| `2` | `postboot3` | `0x404A0000` | `0x07707000` | `0x7E0000` (7.875 MiB) | `0x0770701C..0x0794D014` (2.27 MiB) | `0x0794D014..0x079EC6C3` (637.7 KiB) | `0x079EC6C4..0x079F78E8` (`0xB224` B) | `0x0B3C9000..0x0B3D4224` | `0x0B3D4224..0x0BFA5B60` (`0xBD193C` B) | `0x079F78E8..0x07EE7000` (`0x4EF718` B / **4.935 MiB**) |
| `3` | `postboot4` | `0x40C80000` | `0x07EE7000` | `0x020000` (128 KiB) | *(empty)* | *(empty)* | `0x07EE701C..0x07EE701C` (0 B) | `0x0C119000` (0 B) | `0x0C119000` (0 B) | `0x07EE701C..0x07F07000` (`0x1FFE4` B) |
| `4` | `postboot5` | `0x40CA0000` | `0x07F07000` | `0x0E0000` (896 KiB) | `0x07F0701C..0x07F83C1C` (499.0 KiB) | `0x07F83C1C..0x07FB3DCF` (192.4 KiB) | `0x07FB3DD0..0x07FBFF54` (`0xC184` B) | `0x0C11B000..0x0C127184` | `0x0C127184..0x0C225474` (`0xFE2F0` B) | `0x07FBFF54..0x07FE7000` (`0x270AC` B / 156.2 KiB) |

*(Note: `0x06548F6A` also iterates an auxiliary stage table at `0x06F52C70` with `fp = 0x06F52C70`, which holds sentinel `stage = 0x0000000A`, making `postboot1..5` the sole 5 loaded modules.)*

---

### 1.2 `postboot1` (`0x07267000..0x076E7000`, 4.50 MiB) — GUI / OpenVG / FDL Font / HSP / Factory Diagnostics `[反汇编]`

- **RTOS Task Entries (from `03_program @ 0x063B9D00` / `0x063BA2B4`)**: `0x07267101` (stack `0x09FE6160`), `0x0736384F` (stack `0x09FF5420`).
- **Key Linker Veneer Island**: **`0x073111F0..0x07311E40`** (`788 × 4 B` Thumb-2 `b.w` trampolines: `460 → program`, `322 → postboot5`, `6 → postboot3`).

| VA Range (64 KiB Granularity) | File Offset | Section | Verified Subsystems, Source Anchors & Notable Functions `[反汇编]` |
| :--- | :---: | :---: | :--- |
| `0x07267000..0x07286FFF` | `+0x000000` | `.text` | `LOAD` header (`+0x00..+0x1B`); main GUI/OSD controller task `0x07267101`; waveform update callsite `0x0727BEC2 → 0x0733E5C8`; `apl_*` UI panels. |
| `0x07287000..0x07296FFF` | `+0x020000` | `.text` | UI Page Composer (`0x072890D8`, callsites `0x072895F8`/`0x0728962E`), `GUI_*` layout engine, `gui_cf_coverflow.c` (`0x07290C84`), touch hit-testing. |
| `0x07297000..0x072B6FFF` | `+0x030000` | `.text` | **Native FDL Vector Font & Text Path Engine**: `text_create_path (0x072A09B6)`, `text_release_path (0x072A09BE)`, `text_draw_path (0x072A09F0)`, `fdl_set_prop (0x072A38A8)`, `fdl_open_font_mem (0x072A50BA)`, `fdl_close_font (0x072A5206)`, Thai/Indic shaping (`THAI_*`), `"FDL Font"` signature check (`0x072A93AC`). |
| `0x072B7000..0x072E6FFF` | `+0x050000` | `.text` | Playback/menu widgets, Live View / Playback OSD overlays, dialog boxes, icon compositors. |
| `0x072E7000..0x07306FFF` | `+0x080000` | `.text` | **10-bit HLG Photo (`.HSP`) Stage 1–2**: hardware YC converter (`0x072E804C`, called from `0x072E90C6`), `HlgEncParam` builder (`0x072E82B0 → 0x072E838E → 0x065B627A`); Sleep/Wake EGL teardown (`0x072F5198 → eglTerminate`). |
| `0x07307000..0x07316FFF` | `+0x0A0000` | `.text` + Veneer | **`0x073111F0..0x07311E40`: 788-entry Bidirectional Long-Branch Veneer Island (`program` ↔ `postboot5`)**. |
| `0x07317000..0x07356FFF` | `+0x0B0000` | `.text` | Waveform/Vectorscope UI (`pb1_wfm_update @ 0x0733E5C8`), Focus/Exposure/Q-Menu OSD widgets, histogram/zebra draw loops. |
| `0x07357000..0x07376FFF` | `+0x0F0000` | `.text` | **OSD String/Language Lookup Layer** (`osd_get_lang @ 0x073636A6`, `osd_get_char @ 0x073636AC`, `osd_get_str @ 0x073636F2`), RTOS task `0x0736384F`, Thermistor/DVH factory diagnostics UI (`0x0736058C`). |
| `0x07377000..0x073BB75E` | `+0x110000` | `.text` | External Flash UI (`EXT.FLASH`, `EXT STRB`), In-camera RAW processing (`RAWMain_*`), Aspect/Rotate/Touch-GUI (`PHOTO ASPECT`, `PHOTO ROTATE`, `GUI_SKT_KEY_SET`). Code ends strictly at **`0x073BB75E`**. |
| `0x073BB760..0x07432B1F` | `+0x154760` | `.rodata` | Lookup tables + **Embedded Base `FDL Font\0` (`0x073D7BA4` = `+0x170BA4`)** containing 2,411 base vector glyphs (95/95 ASCII + CJK full-width punctuation). |
| `0x07432B20..0x075BBFFF` | `+0x1CBB20` | `.rodata` | GUI descriptor tables (`GripBottom`, `Horizontally`, `GUI_*`), **76 embedded static JPEG assets** (23 Exif `FF D8 FF E1` + 53 JFIF `FF D8 FF E0`, e.g., scene/guide thumbnails from `0x0750A2BC..0x075BAxxx`). |
| `0x075BC000..0x075BDE4F` | `+0x355000` | `.rodata` | **Factory Service/Calibration Error String Table**: `GYRO*` (`0x075BC257+`), `BIS_*` (`0x075BD66E+`), `LLC_*` (`0x075BDB4F+`), `FOCUS RING` / `APERTURE RING` / `COLOR X/Y` / `LRD/LRDd` / `EYE/JITTER/PHASE/LOCK NG`. |
| `0x075BDE50..0x07643E63` | `+0x356E50` | `.data` LMA | `536.0 KiB` initialized `.data` image (copied at boot to `0x0B147000..0x0B1CD014`; includes runtime display geometry `0x0B352DE8` in `.bss`, FDL context `0x0B14BF4C`). |
| `0x07643E64..0x076E6FFF` | `+0x3DCE64` | `0xFF` Cave | `652.4 KiB` (`0xA319C` B) pure `0xFF` unused space. |

---

### 1.3 `postboot3` (`0x07707000..0x07EE7000`, 7.875 MiB) — VCL Video / SPC Playback / STC Stream / CFS / EXIF+RW2 / HSP HEVC `[反汇编]`

- **RTOS Task Entries (from `03_program @ 0x063B1B88..0x063B9CF8`)**: 18 tasks including `0x077074D3` (`ldb_journal_wbtask.c`), `0x077079A3`, `0x07707F19`, `0x077083AD`, `0x077083DB`, `0x077085E3`, `0x07709B39`, `0x0770DDB9`, `0x077246AB`, `0x077DE793`, `0x0783D967`, `0x0786488D` (`SpcTask`), `0x07890F93`, `0x07891337`, `0x078D4C25`, `0x078D4D23`, `0x078FFF1D`, `0x0790D211`.
- **C++ Architecture**: **526 verified Itanium ABI C++ RTTI classes** in `.rodata` (`0x0794D014..0x079EC6C4`): `Stc*` (218), `Vcl*` (104), `CAvpi*` (65), `Spc*` (33), `Std*` (30), `CAvfw*` (25), `Asc*` (24), `Mp*` (14), `Sco*` (6), `CCall*` (4), `Jpd*` (1).
- **Small Linker Veneer Islands**: `0x07751DD0..0x07751E1C` (19 `b.w`), `0x077BD82C..0x077BD874` (18 `b.w`), `0x077F3914..0x077F395C` (18 `b.w`).

| VA Range (64 KiB Granularity) | File Offset | Section | Verified Subsystems, Source Anchors & Notable Functions `[反汇编]` |
| :--- | :---: | :---: | :--- |
| `0x07707000..0x07726FFF` | `+0x000000` | `.text` | `LOAD` header; **`ldb_journal_wbtask.c`** (`0x0770743C`, media DB journal writeback task `0x077074D3`), database/playlist tasks. |
| `0x07727000..0x07746FFF` | `+0x020000` | `.text` | AVCHD/HDCV/STC core, **HEVC/VCL memory pool allocator (`0x0773E3A0`)**, `rcv_mbx` video task sync (`0x07737D82`). |
| `0x07747000..0x07776FFF` | `+0x040000` | `.text` | **`SpcIf.cpp`** (`0x07756194`), **`VclCmd*.cpp`** (40+ VCL command/event classes: `VclCmdChangeRate`, `VclCmdClose`, `VclCmdEventGop`, `VclCmdEventFileCut`, `VclCmdEventCompDecode/Start/Stop`), playback descriptor `0x077537A2`. |
| `0x07777000..0x077A6FFF` | `+0x070000` | `.text` | **`SpcApi.cpp` / `SpcTask.cpp`**, **MP4/MOV/MML/STC Muxer & Demuxer** (`MP4_*` 184 strings, `MML_*` 152, `MOV_*` 131, `TimeCode` @ `0x0779651D`, Photo Style video tags `0x07795DF8..0x07795EDC`). |
| `0x077A7000..0x077E6FFF` | `+0x0A0000` | `.text` | **`CFS_*`** stream I/O dispatcher (`0x077AADE0`), `HDC`/`NWB` AVCHD writer, **`VclApiBase.cpp` / `VclDirectorDec{Bgm,Mov,Pic}.cpp`**, **`setInitVideoParam (0x077C95B4)`**, `SpcPlayMgr.cpp`, `VclAVInput/OutputManager.cpp`. |
| `0x077E7000..0x07836FFF` | `+0x0E0000` | `.text` | `VclAVInputManagerRec/Trans.cpp`, **`vcl_video_enc_init (0x077F0030)`**, **`Video Decode GAIA Plug-in`** (`0x07807xxx`), **EXIF/TIFF Field Formatters (`0x078044AA..0x07805015`)**, `SpcStateCtrl.cpp`. |
| `0x07837000..0x07886FFF` | `+0x130000` | `.text` | `STC_ASSERT` / `AdjustEndPTS`, `VclApi.cpp`, **`pb3_get_image_desc (0x07864ACC)`**, **`is_over_200m (0x07863E8E)`**, `SpcState{PrePlay,FastFwd,FastRwd,FRCSlowEffect}.cpp`, `SpcEffectNavigator.cpp`, RW2 file handlers (`0x0785E221`, `0x078666A9`). |
| `0x07887000..0x078D6FFF` | `+0x180000` | `.text` | **EXIF IFD0/XMP/MakerNote Engine**: IFD writer (`0x078B061E`), `Software (0x0131)` getter (`0x078B25D8`, call `0x078B25EA → 0x078B043E`), XMP builder (`0x078B26B8`, `http://ns.adobe.com/xap` @ `0x0788C43C`), `ldb_journal_internal.c`, Photo Style EXIF strings (`0x078CEC04..0x078CEC78`), **`ScoCmd_EncodeYcToHlg` (`0x078D3546 → 0x078D3B42 → 0x078D3DC8`)** dual-core HEVC Main10 `.HSP` encoder. |
| `0x078D7000..0x0794D014` | `+0x1D0000` | `.text` | **`Video Encode Plug-in`** (`0x078F7xxx`), **`Video Decode Plug-in`** (`0x07907xxx`), **`CAvpiAsoAudioSource.cpp`**, **`CAvpiVsoVideoSource.cpp`**, **`../base/inc/VclDirector.h`** inline methods. Code ends strictly at **`0x0794D014`**. |
| `0x0794D014..0x079EC6C3` | `+0x246014` | `.rodata` | C++ vtables, 526 Itanium RTTI class names (`10AscApiBase`, `Stc*`, `Vcl*`, `Spc*`, `CAvpi*`, `CAvfw*`), `STC`/`HDC`/`CFS`/`4GB=%s` format tables. |
| `0x079EC6C4..0x079F78E7` | `+0x2E56C4` | `.data` LMA | `44.5 KiB` initialized `.data` (copied to `0x0B3C9000..0x0B3D4224`, containing writable **JPEG IFD0 table @ `0x0B3CC530`**, **RW2 IFD0 table @ `0x0B3CCAA0`**, XMP/Exif templates @ LMA `0x079EE3C6..0x079EE6C8`). `.bss` spans `0x0B3D4224..0x0BFA5B60` (`11.82 MiB`, includes `0x0B3939D8` movie-rec state—wait: `0x0B3939D8` is inside `postboot1` `.bss` `0x0B1CD014..0x0B3C5434`!). |
| `0x079F78E8..0x07EE6FFF` | `+0x2F08E8` | `0xFF` Cave | **`4.935 MiB`** (`0x4EF718` B = `5,175,064` B) pure `0xFF` cave (used by Luminol for `high_tramp_pool @ 0x879F7900`, `s5_net_shm @ 0x87A00000`, `pb3_heap_fallback @ 0x07A60000`). |

---

### 1.4 `postboot5` (`0x07F07000..0x07FE7000`, 896 KiB) — Network Middleware (`Netmw`/`NLW`) & USB-C/PTP/Update Worker (`GOT_*`) `[反汇编]`

- **RTOS Task Entries (from `03_program @ 0x063B45C4` & `0x063BA2BC..0x063BA70C`)**: `0x07F0E091`, `0x07F13E23`, `0x07F20F65`, `0x07F20FE5`, `0x07F21251`, `0x07F212D1`, `0x07F22C87`, `0x07F332B5`, `0x07F4D7BF`, `0x07F7686D`.
- **Internal Veneer Island**: `0x07F6DACC..0x07F6DB34` (26 `b.w` internal stubs).

| VA Range (64 KiB Granularity) | File Offset | Section | Verified Subsystems, Source Anchors & Notable Functions `[反汇编]` |
| :--- | :---: | :---: | :--- |
| `0x07F07000..0x07F16FFF` | `+0x000000` | `.text` | `LOAD` header; `NETAPL_*` network application layer, UPnP/DLNA XML helpers, tasks `0x07F0E091` / `0x07F13E23`. |
| `0x07F17000..0x07F36FFF` | `+0x010000` | `.text` | **`Netmw_*` / `netmw_*`** (180+ strings) RTOS network middleware, `dl_*` downloaders, `HRS_*` High-Res/HTTP services, tasks `0x07F20F65..0x07F332B5`. |
| `0x07F37000..0x07F46FFF` | `+0x030000` | `.text` + `.rodata` | `LUMIX` network service descriptors, `Netmw` XML/HTTP string tables. |
| `0x07F47000..0x07F66FFF` | `+0x040000` | `.text` | **`nlw_nwa_if_link.c`** (`0x07F52678`, RTOS ↔ CPU3 Linux `nwa` link bridge), **`GOT_*`** (`GOT_File_* @ 0x07F4C602`, **OTA/USB-C update worker `0x07F4D32E`**, task `0x07F4D7BF`, staging message `0xC005` / `0xC000` @ `0x07F54150` / `0x07F541C2` consuming 3rd AES key slot `0x08AB4EA8`). |
| `0x07F67000..0x07F83C1C` | `+0x060000` | `.text` | **`USB_Connect()`** USB-C PTP/tethering/MSC host-device stack (task `0x07F7686D`), date/time & file helpers. Code ends strictly at **`0x07F83C1C`**. |
| `0x07F83C1C..0x07FB3DCF` | `+0x07CC1C` | `.rodata` | `Netmw` tables + **`0x07FA7000..0x07FB3DCF` media edit command/error tables** (`mov_*` 113 strings, `mp4ed_*` 68 strings, `mp4_*` 35 strings). |
| `0x07FB3DD0..0x07FBFF53` | `+0x0ACDD0` | `.data` LMA | `48.4 KiB` initialized `.data` (copied to `0x0C11B000..0x0C127184`; includes update global `G = 0x0C11DA38`). `.bss` spans `0x0C127184..0x0C225474` (`1,016.7 KiB`, includes update state `S = 0x0C2110A4`). |
| `0x07FBFF54..0x07FE6FFF` | `+0x0B8F54` | `0xFF` Cave | `156.2 KiB` (`0x270AC` B) pure `0xFF` tail cave. |

---

## 2. Sensor, Exposure, Dual Native ISO, Photo Style & ISP Pipeline

### 2.1 Photo Style System (`0x08CC1864`) & Complete Style ID Map `[反汇编]`

- **Active Photo Style Byte**: `*(volatile uint8_t *)0x08CC1864` (`0x08CC0DA0 + 0xAC4`, accessed at 232 `ldrb/strb #0xAC4` sites across `03_program`).
- **Menu Order Table (`03_program` `.data` LMA `0x0708B90C` → VMA `0x08A6AF54`, 8 B/entry `{ u16 ps_id, u16 flag=0x0104, u32 0 }`, 28 entries + `0xFFFF` terminator)** `[反汇编]`:
- **Gate Functions**:
  - `is_hlg_photo_style (0x066A07E6)`: `(uint32_t)(ps - 0x11) <= 0x0A` → matches **`0x11..0x1B`** (17..27, HLG Photo variants).
  - `is_vlog_style (0x066A07F4)`: `ps == 0x0A || ps == 0x0B` (V-Log / V-Log L).
  - `is_hlg_style (0x066A2034)`: `is_hlg_photo_style(ps) || ps == 0x0C` (HLG Photo variants + Like2100 HLG Video).
- **MakerNote Tag `0x0089` Translator**: `03_program @ 0x067A3B28` (TBB switch on `[r5, #0x5A]`, with secondary range `0x0C..0x10` at `0x067A3BD0`, `0x11` at `0x067A3BCA`, `0x17` at `0x067A3BE2`, `0x1C` at `0x067A3BE6`).
- **String Tables**: `03_program @ 0x0662D3A4..0x0662D49C` (`V-Log`, `V-LogL`, `V-709`, `CINELIKE_D/V`, `STANDARD`, `VIVID`, `NATURAL`, `MONOCHROME`, `L.MONOCHROME`, `SCENERY`, `PORTRAIT`, `HLG`) and `postboot3 @ 0x07795DF8..0x07795EDC` & `0x078CEC04..0x078CEC78` (`CINELIKE_V2/D2`, `L.MONOCHROME_D/S`, `L.CLASSICNEO`, `FLAT`).

| Menu Index | `ps_id` (Hex / Dec) | Style Name | Category / Gate Behavior |
| :---: | :---: | :--- | :--- |
| `0` | `0x00` (0) | Standard (`STD`) | Standard SDR |
| `1` | `0x01` (1) | Vivid (`VIVD`) | Standard SDR |
| `2` | `0x02` (2) | Natural (`NAT`) | Standard SDR |
| `3` | `0x1C` (28) | L.ClassicNeo (`LCLASN`) | Added in V2.x (`postboot3 @ 0x078CEC5C`) |
| `4` | `0x0E` (14) | Flat (`FLAT`) | Low-contrast SDR |
| `5` | `0x05` (5) | Landscape / Scenery (`LAND`) | Standard SDR |
| `6` | `0x06` (6) | Portrait (`PORT`) | Standard SDR |
| `7` | `0x03` (3) | Monochrome (`MONO`) | B&W (filter/contrast struct `MonochromeInfo` @ `0x066D4450`) |
| `8` | `0x04` (4) | L.Monochrome (`LMONO`) | B&W |
| `9` | `0x0D` (13) | L.Monochrome D (`LMONOD`) | B&W (`MONOCHROME_HC` alias @ `0x078CEC1C`) |
| `10` | `0x1D` (29) | L.Monochrome S (`LMONOS`) | Soft B&W (`0x078CEC4C`) |
| `11` | `0x0F` (15) | Cinelike D2 (`CNED2`) | Cinema gamma (`0x078CEC10`) |
| `12` | `0x10` (16) | Cinelike V2 (`CNEV2`) | Cinema gamma (`0x078CEC04`) |
| `13` | `0x09` (9) | Like709 (`709L`) | Rec.709 knee |
| `14` | `0x0A` (10) / `0x0B` (11) | V-Log / V-Log L (`VLOG`) | `is_vlog_style (0x066A07F4) == 1`; Base ISO 640 / 4000 |
| `15` | `0x11` (17) *(..`0x1B`)* | HLG Photo — Standard-HLG | `is_hlg_photo_style (0x066A07E6) == 1`; MakerNote `0x0089 = 0x1001` |
| `16` | `0x17` (23) | HLG Photo — Monochrome-HLG | `is_hlg_photo_style (0x066A07E6) == 1` |
| `17` | `0x0C` (12) | Like2100 (HLG Video) | `is_hlg_style (0x066A2034) == 1`, `is_hlg_photo_style == 0` |
| `18..27` | `0x1E..0x27` (30..39) | My Photo Style 1..10 | 10 user custom preset slots (references base style + Contrast/Sharpness/NR/Sat/Hue/Grain/Highlight/Shadow) |

- **Runtime Style Sub-Parameters `[反汇编]`**: Stored in the settings block rooted at `0x08CC0DA0` (e.g., `MonochromeInfo.{bFilterOn, unContrast, unBullerValue}` and `GrainInfo.{bFilterOn, unGrainEffect, bGrainEffectPreview, unREC_PictSize}` logged at `0x066D4450..0x066D45C3`), synced to ISP parameter descriptors before frame capture.

### 2.2 Dual Native ISO (IMX410 LCG/HCG Circuit Switch & `eep_fix`) `[反汇编][真机转储]`

The DC-S5 uses the 24MP Sony IMX410 full-frame CMOS sensor with dual analog conversion gain circuits (**LCG = Low Native ISO**, **HCG = High Native ISO**):

- **Control Nibbles in Live `eep_fix` RAM Mirror (`0x063029D0`)** `[反汇编]`:
  - `*(u8 *)0x063029D0 [7:4]` — **Rec (Capture/Metering) Dual Native ISO Override**, read by **`0x064B0C68`** (`r2 = 0x063029C6 + 0x0A`, `lsrs r2, #4`): `0 = AUTO`, `1 = FORCE LOW (LCG)`, `2 = FORCE HIGH (HCG)`. Note: when `[r0+0x11] == 1` (specific restricted capture modes `[r0+0x12] ∈ {0x0B, 0x16, 0x17, 0x74, 0x9E, 0xA6, 0xE8, 0xF4, 0xF8}`), `0x064B0C7E..0x064B0CA6` enforces mode-specific circuit rules.
  - `*(u8 *)0x063029D1 [7:4]` — **Mon (LiveView/AE/Burst/Video-Preview) Dual Native ISO Override**, read by **`0x064AE332`** (`r0 = 0x063029D8 - 7`, `lsrs r0, #4`): `0 = AUTO`, `1 = FORCE LOW (LCG)`, `2 = FORCE HIGH (HCG)`.
- **Factory Threshold & Hysteresis Table in `eep_fix.bin` (`0x0630291C..0x0630295C`)** `[反汇编]`:
  - `0x0630291C` (`u16`) = `0x02AB` (`683` = `2.67 EV` in 8-bit fractional EV units, `256/EV`)
  - `0x0630291E` (`u16`) = `0x002B` (`43` = `+0.17 EV` Live View LCG↔HCG hysteresis!)
  - `0x06302920` (`u16`) = `0x0555` (`1365` = `5.33 EV`)
  - `0x06302922..0x06302954`: `int16_t` SV switch thresholds (`0x0600`, `0x0300`, `0x0400`, `0x0700`, `0x0500`, `0x7FFF` sentinel) consumed by **`0x064A46AA`** (circuit selector called by `0x066F4A32` with `hyst=1` for LV and `0x06710B4E` with `hyst=0` for Rec).
- **Live Hardware Telemetry RAM** `[反汇编][真机转储]`:
  - `*(u8 *)0x08B442BA`: Active Live View (Mon) IMX410 circuit (`0 = LCG`, `1 = HCG`), updated every VSync by `0x066F49E2`.
  - `*(u8 *)0x08B442E6`: Active Capture/Metering (Rec) IMX410 circuit (`0 = LCG`, `1 = HCG`), updated by `0x0671245E`.
  - `*(u16 *)0x08B442B2`: Live View IMX410 12-bit analog gain register (`0..3966`), written at `0x066F49EC`.
- **Critical Interaction with Shutdown EEPROM Flush (`0x066BFE9A`)** `[反汇编]`:
  - Committed power-off State 4 (`0x066C0D9C: BL 0x06839C02(8)`) and State 6 (`0x066C113C: BL 0x06839C02(8)`) execute **`0x066BFE9A`** **BEFORE** `dram_sleep (0x0644F9BE)`.
  - Inside `0x066BFE9A` (`r4 = 0x08AA10FC`): if `[r4+0x0C] != 0` OR `[r4+0x2C] == 1`, firmware calls `0x068323E6` + `0x06832402` which **flushes live `eep_adj (0x062E0000)` and `eep_fix (0x06300000)` back to NAND**! Any firmware modification or plugin mutating `0x063029D0` in RAM **must** atomically restore it at `0x066C0D9C`/`0x066C113C` (prior to `0x066BFE9A`).

### 2.3 Live View 9³ Hardware 3D-LUT (`AVIO`) `[反汇编][真机转储]`

- **Hardware Constraints**: AVIO CH0 (`struct @ 0x090DB808`, stride `0x2190`, MMIO base **`0x7C050800`**, LUT SRAM uploader `0x065F3FEC → 0x7C051E00`) supports **`9 × 9 × 9 = 729` nodes × 6-bit RGB (`0..63`)**, packed as 4 B/node with header `{ u16 0xBEEF, u16 1 }` and 8-octant permutation table **`0x06E39EB4`** (verified u16 pairs `(0,0), (1,0), (0,1), (1,1), (0,2), (1,2), (0,3), (1,3)...` consumed by `0x067BDF88`).
- **Slot Architecture**:
  - Slot pointer table: `*(u32[8] *)0x08A9D47C` (slots `1..4` user/built-in LUTs; default V-Log View Assist slot 1 ROM pointer `0x070EF0C0`).
  - **Slot 0 EEPROM storage**: **`0x062B6000`** (`eep_ow_a + 0x16000`), verified binary header `ef be 01 00 41 10 00 00...` (`0xBEEF, ver=1`).
- **Control & Dispatch (`0x066AE6BC` / `0x066AE6EC`)** `[反汇编]`:
  - `lv_lut_apply (0x066AE6BC(slot, lcd_en, hdmi_en))` validates `slot < 5`, `lcd_en < 2`, `hdmi_en < 2`, then calls `0x066AE540(lcd_en, slot)` (LCD) and tail-calls `0x066AE4FE(hdmi_en, slot)` (HDMI).
  - Caller `0x066AE6EC` has 3 gate calls: `0x066AE702` (`BL is_hlg_style`), `0x066AE7C4` (`BL is_vlog_style`), `0x066AE7DC` (`BL lv_lut_apply`).
  - Suppression/state vars: `0x08AA45B5` (`lv_suppress`), `0x08AA0CA7` (`disp_mode`, `2` = Playback/Auto Review), `0x08A9D471` (`force_dirty`), `0x08AA0CB6`/`0x08AA0CB9` (`lcd`/`hdmi` dirty), `0x08BDC310`/`0x08BDC314` (`lcd`/`hdmi` VA type), `0x08CC576A/B/C` (`slot`, `lcd_en`, `hdmi_en`).
  - **S1 Half-Press Color Shift Root Cause `[真机转储]`**: AVIO registers `0x7C050800+0xE4..0x148` are unchanged on S1; the shift occurs upstream when sensor LV switches `60 fps → 240 fps` DFD (`0x08AA0298: 0x3C → 0xF0`).

### 2.4 Still Capture Pipeline (Still DAG, CDU JPEG, `koutei`, RW2/EXIF/XMP, `.HSP`, 96MP High-Res) `[反汇编][真机转储]`

1. **Still DAG Scheduler (`0x0653F322` normal / `0x0653FD8C` alt, callsites `0x065406CA` / `0x065406A4`)**:
   - Builds `0xE0`-byte Stage structs (Resizer `kind=1`, CDU `kind=4/5`).
   - Core scheduler **`0x063FD3B8..0x063FD4BE`** performs a **single forward pass `i = 0..count-1`** clearing `done_mask` each sweep; any `stage[i].dep_mask` referencing `bit >= i` causes permanent deadlock. Stage index remapping slots reside in `ctx->cfg+0x1F0..0x208`.
2. **Hardware CDU / JPU JPEG Encoder (`0x068243C0`, MMIO `0x7C156000..0x7C1578xx`)**:
   - Invoked from `0x0677A6E6` (Site A) and `0x06890D38` (Site B) via dual RTOS worker tasks CH 0 (`0x06890C2C`) and CH 1 (`0x063BE8D0`, 4-deep queues @ `0x06716660`).
   - Registers: `0x7C156004 bit0` (start), `0x7C157078` (Y phys), `0x7C157084` (C phys), `0x7C157808 bit1` & `0x7C15603C bit6` (done), `0x7C156050/2C/30/34` (4-byte BE output length minus `0x0E`).
   - Input format: Semi-planar NV16/NV12 with **signed `int8_t [Cb, Cr]`** (Milbeaut 2's complement) and **128 B-aligned stride** (`6000 → 6016`).
   - Pure-JPEG mode runs a 2-pass rate-estimation (`param+0x74 == 0xFFFFFFFF`, decimated `stride × k`, `k ∈ [2..8]`) followed by full-frame encoding; `param+0x58` is hardware bit-19 cap enable (also `1` on formal passes).
3. **`koutei` General-Purpose HW JPEG Codec & Blitter**:
   - `0x067C0F7A` (JPEG decode → `0x067B5C70`), `0x0654A3D0` + `0x0654EB86` (JPEG encode with auto quality-retry), `0x067C08A0` (4-mode Blit), and 20-slot NAND table `0x06F167C0` *(note: `DYC0` `+0x0C = 0x00F00140` is `{u16 width=320, u16 height=240}`, NOT a virtual address — see [`COPROC_CDNN_USBCHARGE_AND_FORMATS.md`](COPROC_CDNN_USBCHARGE_AND_FORMATS.md) §4.1)*.
4. **RW2 RAW Writer & EXIF / MakerNote / XMP Tables (`postboot3`) `[反汇编]`**:
   - Driven by writable 16-byte/entry tables `{ u32 (tiff_type<<16)|tag_id, u32 count, u32 field_off, u32 handler_thumb }` in `postboot3` `.data`:
     - **JPEG IFD0 (`VMA 0x0B3CC530`, `LMA 0x079EFBF4`, 19 entries)**: Tags `0x010F` Make (`0x07804AA7`), `0x0110` Model (`0x07804B07`), `0x0112` Orientation, `0x011A/B` Resolution, `0x0128` Unit, `0x0131` Software (`0x078B25D9`, calls `0x078B043E` at `0x078B25EA`), `0x0132` DateTime, `0x013B` Artist, `0x013E/F` Chromaticity, `0x0211/3` YCbCr, `0x8298` Copyright, `0x8769` ExifIFD, `0x8825` GPSIFD, `0xC4A5` PrintIM, `0xC6D2/3` PanasonicTitle.
     - **RW2 IFD0 (`VMA 0x0B3CCAA0`, `LMA 0x079F0164`, 16 IFD0 + EXIF sub-IFD entries)**: `0x0103` Compression, `0x010F/10` Make/Model, `0x0111` StripOffsets, `0x0112/28/31/32/3B`, **`0x02BC` XMLPacket (XMP via `0x078B27D5`)**, `0x8298`, `0x8769`, `0x8825`, Panasonic RW2 tags `0x9001/9002/9005`, plus EXIF tags `0x829A` ExposureTime, `0x829D` FNumber, `0x8822/27/30/31` ISO, `0x9000` ExifVersion, `0x927C` MakerNote (`0x07804999`).
   - IFD writer entry: `0x078B061E`; XMP builder: `0x078044AA → 0x078B26B8` (`http://ns.adobe.com/xap/1.0/` @ `0x0788C43C` & LMA `0x079EE5BC`/`0x079EE6C8`).
5. **10-bit HLG Photo (`.HSP`) & `yc_compress` Pipeline (`postboot1` → `postboot3`) `[反汇编][真机转储]`**:
   - Container: Little-Endian TIFF (`II*\0`, 15-tag IFD0) encapsulating CTA-2072 HEVC Main10 bitstream.
   - Stage 1 (`postboot1 @ 0x072E90C6 → 0x072E804C`): HW scaler/converter (`0x065C6316`). `conv_cfg[+0x34] = 10` (10-bit), `conv_cfg[+0x36] = yc_compress`. Stock sets `1` (`fmt = 0x8AB1`, 64B-aligned FBDC, `5984×4000` stride `0x2F80 = 12,160 B`); setting `0` selects native uncompressed **`0x0A31` 8+2 Split-Plane 4:2:0** (`Y_MSB | C_MSB | Y_LSB | C_LSB`, verified via `0x072E81BE`/`0x072E83BC`).
   - Stage 2 (`postboot1 @ 0x072E916A → 0x072E82B0 → 0x072E838E → BL 0x065B627A`): Builds `HlgEncParam` (`+0x14=1`, `+0x1C=yc_compress`, `+0x20..+0x34` plane ptrs/strides, `+0x40/+0x44` `5984×4000`).
   - Stage 3 (`postboot3::ScoCmd_EncodeYcToHlg @ 0x078D3546 → 0x078D3B42 → 0x078D3DC8`): Dual-core HEVC Main10 hardware encode; natively supports both `yc_compress=1` and `yc_compress=0` (tile offsets @ `0x078D02B6..0x078D02E2`).
6. **96MP High-Resolution Multi-Shot Mode (`sfw_front_module_still.c` & `ipu`) `[反汇编]`**:
   - Front-end controller: **`sfw_front_module_still.c`** (`0x06530324`), managing `bHrsCompositeRaw` (`0x06530280`) and `sHrsRawMeta.{psBuffer, ulAdrLsi, ulSizeByte}` (`0x065302A0..0x065302EC`) alongside multi-shot/bracket flags (`ulMultiAsyMode`, `bWbBracketMode`, `bMonRawBurst`).
   - **96MP High-Res Synthesis Engine (`[45..47] hr_c_prog / hr_d_prog / hr_c_ddr`, 363 KiB CEVA-XM4 @ `0x84168000`) & `HandHeldModeSW` Unlock Verdict**: Actual 96MP synthesis runs on **`hr_*` CEVA-XM4** (while `ipu_data.bin` is 100% zero and `ipu_code.bin` has only 3,936 non-zero bytes). The `ipu_in` debug dumper at **`0x065BBDD4..0x065BC400`** prints 16 input frame pointers (`InAdr_img1..InAdr_img16`, string `InAdr_img11` at `0x065BC0BC` — *not a struct VA*, see §5 Errata #8), `OB`/`WB`, `MoveCollectionSW`, **`HandHeldModeSW`** (`0x065BC2AC`), and `tri_NumOfFrame`/`hheld_NumOfFrame`. **Wave-2 Verdict**: `HandHeldModeSW` (`*(uint8_t*)0x08CC57C8 = 1`, with High-Res ON & IBIS ON) is **NOT stubbed** — all 6 callers of `0x064A86D6` (`is_handheld_hr`) activate mode `0x502`, populate 16 frame buffers (`88.78 MiB`), load real non-zero SV-interpolated tuning table `0x06FD0C04`, and `osdover.bin` already includes `"Handheld High-Res"` (`str_id 0x0B9E`); only the UI toggle is hidden (see [`SENSOR_ISP_RAW_AND_LIVEVIEW.md`](SENSOR_ISP_RAW_AND_LIVEVIEW.md) §2.2).
   - Output JPEG dimensions for 8-shot synthesis: `12000×8000` (3:2 XL, stride `14592`), `10656×8000` (4:3 XL), `12000×6736` (16:9 XL), `8000×8000` (1:1 XL, stride `10496`), plus LL variants (`7552×5664`, `8496×4784`, `5664×5664`).

---

## 3. Video Recording & HDMI Output Pipeline

### 3.1 Video Mode Selection Chain & Decoded `rec_mode` Table (`0x06E3B180`, 243 Entries) `[反汇编]`

The full video configuration pipeline flows through 6 stages:
1. **Menu & Validator Tables (`03_program`)**:
   - Validator whitelists: NTSC `0x06F15E30` (52 entries, strict `(qid, qid|0x8000)` pairs), PAL (34 entries).
   - ROM-in-RAM master template: `0x07089524` → `.data` active templates: NTSC `0x08A68B6C` (34 entries), PAL `0x08A68C84` (22 entries) → Live UI menu table: **`0x08A6836C`** (max capacity **92 entries**, `0x08A6836C..0x08A68653`, immediately before next stock table at `0x08A68654`).
   - UI row descriptor lookup: `0x066B2848(qid)` → 40 B row in `0x08AA45E0` (221 rows; `+0x08` = `res_cls`, `+0x0C` = `fps_code`, `+0x24` = `is_10bit`).
   - MOV/MP4 container jump table: **`0x067E6DD8`** (`0x03FA` = fmt 0 fallback, `0x03FC` = fmt 6 MOV).
   - Frequency cleaner & 6 hardware safety guards (`0x066B777E`, `0x06462892..0x06462968`, including APS-C crop lock `0x0668642E`, VFR/S&Q `0x066B26E6`, HDMI RAW gate `0x08CC59E6`).
2. **Master `rec_mode` Table (`03_program @ 0x06E3B180..0x06E3EA73`, 60 B/entry × 243 entries)** `[反汇编]`:
   - Referenced by **`0x0656E0D8`** via lookup `0x0656DCE0` and field getters `0x0656DDAA..0x0656DE06`. *(Note: `0x06E3B090` in `hardware-and-fw.md` is off by `-0xF0` B; see §5 Errata #6!)*

| Offset | Type | Getter | Verified Semantic Meaning `[反汇编]` |
| :---: | :---: | :---: | :--- |
| `+0x00` | `u32` | — | `rec_mode_id` (`0x000F..0x02EE`; e.g., `0x02AB` = 5.4K OG, `0x02AC..0x02AE` = 5.9K, `0x02B6..0x02D0` = 4K/C4K/4K-A 400M ALL-I, `0x02ED/0x02EE` = 6K OG `PFA`/`PFB`?) |
| `+0x04` | `u32` | — | `container_codec_cls`: `0`=AVCHD, `1`=MP4 H.264, `4`=MP4/MHS, `5`=MOV H.264, `8`=MOV HEVC 10-bit |
| `+0x08` | `u32` | — | `fps_id` (`0`=23.98p, `1`=29.97p, `2`=59.94p, `3`=50p/59.94p, `8`=24.00p, `9`=48/50p) |
| `+0x0C` | `u32` | — | `gop_fps_group` (`5`=30p/25p, `6`=60p/50p, `10`=24p/23.98p) |
| `+0x10` | `u32` | — | `chroma_bitdepth_cls`: `0`=8-bit 4:2:0, `1`=10-bit 4:2:2, `2`=10-bit 4:2:0 (HEVC) |
| `+0x14` | `u32` | — | `intra_profile_flag`: `0`=H.264 LongGOP, `1`=HEVC LongGOP, `2`=H.264 ALL-I |
| `+0x18` | `u32` | `0x0656DDAA` | **Target bitrate in bps** (e.g., `21000000`, `100000000`, `150000000`, `200000000`, `400000000`) |
| `+0x1C` | `u32` | `0x0656DDB8` | `codec_family`: `0`=H.264 4:2:0, `1`=H.264 10-bit 4:2:2 ALL-I, `2`=HEVC 10-bit 4:2:0 |
| `+0x20` | `u32` | `0x0656DDC6` | `resolution_sensor_cls`: `2`=5.9K, `4`=6K Open Gate (`5952×3968`), `7`=4K (`3840×2160`), `9`=4K-A (`3328×2496`), `11`=C4K (`4096×2160`), `12`=FHD (`1920×1080`) |
| `+0x24` | `u32` | `0x0656DDD4` | `scan_audio_flag` (`1`=progressive/LPCM, `0`/`2`=interlaced/AAC) |
| `+0x28` | `u32` | `0x0656DDE2` | `sub_flags` (`0`) |
| `+0x2C` | `u32` | `0x0656DDF0(id,0)` | **`enc_mode_0` (NTSC / primary)**: `0x00xx/0x01xx` = H.264 8-bit 4:2:0 (2-core), `0x10xx` = HEVC 10-bit 4:2:0 (2-core, e.g., `0x1056..0x1059` 5.9K, `0x1002..0x1004` 6K OG), `0x20xx` = H.264 10-bit 4:2:2 (1-core) |
| `+0x30` | `u32` | `0x0656DDF0(id,1)` | **`enc_mode_1` (PAL / alt)** |
| `+0x34` | `char[4]` | — | 3-char internal mode tag (`"FHD"`, `"POA"`, `"POE"`, `"POF"`, `"PEL"`, `"PEH"`, `"PEG"`, `"PDD"`, `"PFA"`, `"PFB"`, `"MHS"`, etc.) |
| `+0x38` | `u32` | — | `sensor_crop_profile_idx` (`0`, `21`, `38`, `41`, `46`, `50`, `52`, `54`, `58`) |

*(Note: 5.4K Open Gate `0x00F0`/`0x00EF` (`res_cls=0x0B`) maps via `0x0649D9EE` to sensor key `0x2E`, which has **0 entries** in the 22-subtable CMOS driver table `0x06FB0770`, causing permanent `rcv_mbx` deadlock at `0x07737D82`.)*

### 3.2 Rate Control (`RCP`, `rc12`, `VBV2`), `setInitVideoParam` & HEVC Pool Limits `[反汇编]`

- **116-byte RCP Profile (`0x065AF25C(enc_mode)`)**: Branches on `enc_mode < 0x1000` (H.264) vs `>= 0x1000` (HEVC/422) into ROM tables `0x06A04000..0x06A0B000` (`29 × u32`):
  - `w[0]` = VCL pool (`91 MiB` for 6K OG @ `0x06A08AD8`, `83–91 MiB` for 5.9K @ `0x06A08C34`, `70 MiB` for 4K HEVC @ `0x06A07DB4`, `0` for 4K 400M ALL-I @ `0x06A0AE30`).
  - `w[2]` = ref/recon buffer (`39 MiB` 6K OG, `34 MiB` 5.9K); `w[3]` = bitstream/work buffer (`61 MiB` 6K OG, `50 MiB` 5.9K).
  - `w[6], w[7]` = nominal/peak bitrate; `w[17]` = hard-clamp enable (`1` triggers `96M/core` = `192M` clamp at `0x06547BF4`); `w[18]` = soft cap (`192M` HEVC, `400M` ALL-I); `w[24]` = CTU/MB scale (`0xB430` for 6K OG = 2.86× 4K).
- **12-byte Hardware Rate Control (`0x065A6742(enc_mode)`)**: Parallel switch structure returning `rc12` (e.g., `(206249, 185624)` for 200M HEVC), paired with secondary VBV2 refill rate `struct_74C[+0x654]` (`0x069C1E5C..0x069C25A8`, stock `182,400`).
- **Downstream `postboot3` Encoder Init & Pool Ceiling**:
  - **`setInitVideoParam (0x077C95B4)`** *(NOT `0x077C96B0`, which is mid-function — see §5 Errata #7!)*: Populates `vcl_init_param` (`r4`) from `r5` (`+0x10..+0x20` → `+0x68..+0x78`, `+0x58` TBB mode switch → `+0x8C`, `+0x28..+0x64` → `+0x98..+0xAC`), feeding `vcl_video_enc_init (0x077F0030)` and `is_over_200m (0x07863E8E)`.
  - **HEVC Pool Allocator (`0x0773E3A0`)**: Enforces hardcoded ceilings via `0x0773E364` against `0x0B3C90CC`/`0x0B3C91CC` descriptors: `pool 0x4D = 91 MiB`, `pool 0x4F + 0x50 = 84 MiB/core`, `pool 0x16 = 50 MiB` (with `0x1800000 = 24 MiB` and `0x1A00000 = 26 MiB` sub-pools at `0x0773E468..0x0773E472`).

### 3.3 Recording Time Limits, 4 GiB Splitting, Thermal Shutdown & Metadata `[反汇编]`

- **Recording Time Limit Calculator (`03_program @ 0x06826102..0x068261B8`)** `[反汇编]`:
  - Initializes max duration state `*(u32 *)0x08CC2048` (`0x08CC1DA0 + 0x2A8`): if `*(u8 *)0x08CC4B76 != 0` → `0x00057E3F` (`359,999 s` = **99h 59m 59s**); else `0xB784` (`46,980 s` = **13h 03m 00s**).
  - If `0x066C1C46() == 0` → returns `0` (unlimited).
  - If EU/29m59s flag `0x064502F4() != 0` (or `0x066C1C72() == 0x116 && [0x08CC4B76] == 0`) → sets `r5 = 0x707` (**1,799 s = 29m 59s**) and stores `0x707` to `0x08CC2048`.
  - If `0x066B2340() != 0 && *(u8 *)0x08CC563C ∈ {1, 2}` (high-heat / high-spec modes) → clamps at **`0x384` = 900 s (15m 00s)** (`0x068261AC`).
  - If VFR/S&Q (`0x066B26E6()`) OR (`res_cls ∈ {5, 6, 8}` AND (`fps_code ∈ {6, 7}` [50p/60p] OR (`fps_code ∈ {0..3}` AND `10-bit == 1`))) → clamps at **`0x708` = 1,800 s (30m 00s)** (`0x0682616E`).
  - Return instruction **`0x068261B6: mov r0, r5`** (`0x4628`): patching to `movs r0, #0` (`0x2000`) returns `0` (unlimited recording duration).
- **4 GiB File Splitting & Thermal Shutdown**:
  - `postboot3` MP4/MOV/STC muxer handles FAT32 4 GiB split tracking (`"4GB=%s\n"` @ `0x07989473`, `VclCmdEventFileCut.cpp` @ `0x07766FD0`); exFAT (`>= 64 GB`) uses 64-bit VFS (`0x0685C660..0x0685C904`).
  - Overheat protection: Thermistor ADC sensing (`postboot1 @ 0x0736058C`), event token `"OVERHEAT"` (`0x07085116`, key/event table `NOTIFY_OVERHEAT`), setting power-off reason bit **`0x08`** in `*(u32 *)(0x08AA10FC + 0x34)` via `0x066C1486(8)`!
- **MP4/MOV Muxer & P2/AVC XML Metadata (`0x066E0000..0x06740000` & `0x065C0000..0x065D0000`)**:
  - `03_program @ 0x066E0000..0x06740000` contains **213 XML schema tags** (`<ClipMetadata>`, `<EssenceList>`, `<CaptureFrameRate>`, `<LensModelName>`, `<LensZoom35mmEquivalent>`, `<NDFilterAttenuation>`, `<CameraMasterGainAdjustment>`, `<RGain>`, `<ShutterSpeedAngle>`, `<ShutterSpeedTime>`, `<Timecode>`, `<TimecodeType>`); `0x065C986D..0x065C99A4` contains `<ClipMain>` P2/AVC-Ultra wrapper tags.
  - `postboot3 @ 0x07787000..0x07797000` implements `MP4_*` / `MOV_*` / `MML_*` muxing and SMPTE Timecode formatting (`0x0779651D: "TimeCode=%u:%u:%u.%u(%s), UserBinary=%.2x..."`, `0x078CFD41: "<Timecode>"`).
- **HDMI Output, Clean HDMI, RAW-over-HDMI & Timecode**:
  - HDMI video/audio sync control: **`AVSYNC_HdmiStart()`** (`0x06598978`, log string @ `0x06598AC4`) / **`AVSYNC_HdmiEnd()`** (`0x0659898E`, log string @ `0x06598AEC`), HDMI output mode & colorspace management `HDMI_output:%d->%d` (`0x0646DCBC`), `HDMI_GetColorSpace()` (`0x0646DD44`), `HDMI_Notice(on:%d)` (`0x0646E7AE`), and HDMI-CEC (`cecsys_SndKeyPressCommand`).
  - **RAW-over-HDMI**: Gated by `*(volatile uint8_t *)0x08CC59E6 == 1` (checked at `0x06462962..0x06462968` to enforce the strict 5.9K/4.1K/3.5K 12-bit ProRes RAW / BRAW HDMI whitelist). Clean HDMI OSD suppression is controlled via `postboot1` display plane routing (`0x0B352DE8`, `1280×720`/`1920×1080` HDMI scanout) and `0x08CC576C`/`0x08BDC314` (HDMI View Assist LUT).

---

## 4. L-Mount Lens, AF, IBIS/OIS, Mechanical Shutter (`MSHUT`) & Flash

### 4.1 L-Mount Lens Subsystem `[反汇编]`

- **Hardware Bus & Companion DSP Interface (`[反汇编]` Wave-2 Corrected)**:
  - **TRUE L-Mount Bus**: Runs on **`0x7B040000` (`0x7B` Dual-Core DSP Core #1)** — PMEM `0x7B060000 ← 0x06A5D918`, DMEM `0x7B040000 ← 0x06A6D918`, mailbox `0x7B044000`, doorbell `0x7C140750/60`, INTIDs `183/185`, physical mount detect GPIO **`0x7F080C00 bit 4`**, `"LDAFR"` framing (`0x068FCFDC`), 3 baud tiers (`114.9 kHz / 964.3 kHz / 1.929 MHz`). *(Erratum: `0x7B193400` / `0x067091F2..0x0670B20C` / `0x7F080814` is actually the **Sony IMX410 CMOS Sensor** serial bus, NOT L-Mount; full L-Mount protocol & direct Focus/Aperture motor control APIs are in [`LENS_AF_MOTOR_AND_XM4_BOXES.md`](LENS_AF_MOTOR_AND_XM4_BOXES.md) §1–§2.)*
- **Master Lens Information RAM Struct (`0x090C5D30`)**:
  - Referenced by **427 literal pools** across `03_program` (complete 503-offset field table in [`LENS_AF_MOTOR_AND_XM4_BOXES.md`](LENS_AF_MOTOR_AND_XM4_BOXES.md) §1).
  - Key fields:
    - `+0x4D4`: Lens mount/comm state (physical mount GPIO = `0x7F080C00 bit 4`, comm active = `*(u32*)(0x08AA9534+0x24)`; note `+0x614` is actually the AF/MF focus control state machine `0..4`, paired with `+0x610`).
    - `+0xA18` (`0x090C6748`): Lens vendor/protocol descriptor word, populated by `0x067412CE → 0x065B19F0(lens_id)` from the **17-entry** vendor/ID lookup table at **`0x06F4B4DC..0x06F4B55C`** (`8 B/entry`, inverse lookup `0x065B19D8` terminates at `w0 == 0xFFFF`).
  - **Focus Distance (mm)**: `+0x6A0` (written by `0x0662449A ← 0x066544FE()`), mirrored to `*(volatile uint32_t *)0x08B46B54` by `0x067519DE`.
- **Lens Firmware Update (`.lin`) & Force-Flash / Unbrick Mode**:
  - File framing magic strings: **`LENS-UPDATE-FILE-SOF:`** (`0x068C6044`), **`LENS-UPDATE-FILE-EOH:`** (`0x068C6484`), and obfuscation/XOR key tag **`TAKO!YAKI`** (`0x068C64A0`).
  - **Force-Flash Flag**: `*(volatile uint8_t *)0x08AA96F4`, set to `1` by `0x067412C0` (triggered at boot via `Burst II [ADC≈319] + AF-ON + PLAY + SD` → `0x065452CC`), read by getter **`0x067412C8`**.
  - `0x067412C8` has **exact count = 12 callers**:
    1. **`0x068C5646`** (lens `.lin` header validator): when non-zero, bypasses mount/vendor/version comparisons (`0xC0`/`0xD0` errors), calls `0x067412CE([r4+4])`, shifts version `r0 >>= 4`, and forces return **`0x33` (ACCEPT)**!
    2. **11 AF/OIS/Lens communication error suppression sites**: `0x065181B2`, `0x065363AA`, `0x065853E4`, `0x065CF6CC`, `0x066588EA`, `0x0665F746`, `0x0666020C`, `0x0671737C`, `0x067173B2`, `0x0671767C`, `0x067182A6`.
- **`lens_hist` Persistent Database (`[18] lens_hist`)**:
  - NAND SVA **`0x40EA0000`** ↔ Live RAM DMA mirror **`0x06360000..0x063AFFFF`** (`0x50000` B = **320 KiB**; NAND partition 384 KiB), pointers `0x08E21F78/7C`, loaded by **`0x0683234A`** and flushed on shutdown by **`0x068321FE`** (called via `0x068324CA`). Must NEVER be treated as free RAM.

### 4.2 Autofocus (AF), DFD & CEVA-XM4 AI Subject Detection `[反汇编][真机转储]`

- **DFD & Sensor Frame-Rate Arbitration**:
  - Sensor arbiter context: **`0x08AABA20`** (`+0x18` target slot desc ptr, `+0x1C` prev slot desc ptr, `+0x14` = `0x08AABA34` idle state, `+0x28` = `0x08AABA48` 20-slot request array); FPS tables `0x06FAF7F8` (slot `0x00` LCD LV) and `0x06FAF8E8` (slot `0x12` AF/pre-shutter).
  - Live telemetry: `*(u32 *)0x08B44240` (`60` or `120` fps), `*(u32 *)0x08AB1708` (`0x08`=60fps, `0x0A`=120fps), `*(u8 *)0x08AA0298` (`0x3C`=60fps, `0xF0`=240fps DFD burst readout).
  - **DFD Control Block**: **`0x08AB17A4`** (`+0x02` flag2, `+0x03` `is_dfd`, `+0x10` req, `+0x18` `dfd_state`); DFD exit transition **`0x066642CC`** (sole caller `0x06664348`) coordinates `0x065A254E` / `0x065A25B2` sensor mode switching.
- **ARM ↔ CEVA-XM4 (`hm_*` / CDNN) Subject Detection Interface (`03_program @ 0x067E0780..0x067E087F`)**:
  - Control structure: **`0x08AA7AD8`**:
    - `+0x0C` (`0x067E0832`): `4 MiB` (`0x400000`) multi-subject CDNN model (`[43] hm_d_nw`: 6 classes `__background__`, `person`, `person_face`, `animal`, `animal_face`, `bird_face`; PVANET-lite `256×384` input, 9600 anchors, NMS `0.3`).
    - `+0x10` (`0x067E083E`): `4 MiB` (`0x400000`) single/portrait CDNN model (`[44] hm_d_nw_sng`: 3 classes `__background__`, `person`, `person_face`).
    - `+0x14` (`0x067E084A`): Detection result / work buffer.
    - `+0x1C` (`+0x40` via `0x067E0822`): `[41] hm_c_ddr` (`0x84268000`, 3 MiB CEVA-XM4 code, skipping 64 B header).
    - `+0x20` (`+0x40` via `0x067E082A`): `[42] hm_d_ddr` (`0x84568000`, 1 MiB CEVA-XM4 data, `MC891_100/trunk/hudet/src/detect.c`).
  - Loader `0x067E07FE`: loads `[39] hm_c_prog` (`0x439A0000`, `0x20000` B → `0x83E90000`) and `[40] hm_d_prog` (`0x439C0000`, `0x40000` B → `0x83EA0000`) via `0x068099B6`.
- **Focus Peaking**: `vAF_CalPeakingSet` @ **`0x06598158`** (log string @ `0x06E3AB3C`, not code!), **`AVIO_PLANE_SetPeaking(output, thresh, color)`** @ **`0x0659833C`** (`output` 0=LCD/1=HDMI, `thresh` 0..5 / 6=OFF, `color` 0..9 indexing 10×3B RGB palette `0x06E3AB0C`), and dual-output wrapper `0x0659E9C8`. Full XM4 real-time detection boxes (`0x08D0E488`) in [`LENS_AF_MOTOR_AND_XM4_BOXES.md`](LENS_AF_MOTOR_AND_XM4_BOXES.md) §4.

### 4.3 5-Axis IBIS (BIS) & OIS / Dual I.S. `[反汇编]`

- **BIS / Gyro Filter & Telemetry Strings (`03_program @ 0x06EC28AF..0x06EC3150`)**:
  - Dual-stage biquad/IIR actuator loop parameters (`0x06EC28AF..0x06EC2940`): `A1/A2/B` channels with `Kmc` (mechanical gain), `LPF1 fc`, `LPF2 fc`, `LPF2 Q`, `error`.
  - 3-Axis Temperature-Compensated Gyro DC Offset Calibration (`0x06EC3040..0x06EC3150`, referenced by **`0x0672720C`**): `TempMin`, `TempMax`, `Temp`, `YawDC`, `PitDC`, `RolDC`, `YawRel`, `PitRel`, `RolRel`, `HiRelYaw/Pit/Rol`, `AdjDcYaw/Pit/Rol`, `CalcHiDCYaw/Pit/Rol`, `RelLVHi*`, `LowRelDc*`, `LowRelLV*`.
  - Factory log output files: `gyro_yaw.txt` (`0x0678E04C`), `gyro_pit.txt` (`0x0678E060`).
  - **BIS Noise Reduction (Audio)**: `BISNR_Init()` (`0x064C591D`), `BISNR_GetAdjmemAdr()` (`0x064C54A2`), `BISNR_SetPrmWindnoise()` (`0x064C5931`), `BISNR_SetPrmEq()` (`0x064C5951`), `BISNR_SetPrmRefAttGain()` (`0x064C5995`) — suppresses IBIS voice-coil hum from internal microphones!
  - **Factory Error Diagnostics (`postboot1 @ 0x075BC257..0x075BD7xx`)**: `GYRO*` (19 strings), `BIS_*` (8 strings), `LLC_*` (9 strings, Lens-Link Control for Dual I.S. 2).
- **Per-Body Gyro/Hall Calibration in `eep_adj` (`0x062E0000..0x062FFFFF`, 128 KiB)**:
  - `03_program` references **708 unique addresses** inside `eep_adj`!
  - Structured temperature-indexed calibration pointer table at **`0x06E3EB68..0x06E3ED40`** (`24 B/entry`: `{ temp_idx, ptr_0240+2i, ptr_0260+2i, ptr_02A0+2i, ptr_02E0+2i, ptr_0320+2i }` and second bank `0x0200/0220/0280/02C0/0300` for Yaw/Pitch/Roll temperature curves).
  - Factory-populated non-zero defaults in `eep_adj.bin`: `+0x00120`, `+0x02A00`, `+0x04430`, `+0x04EA0`, `+0x06060..0x0608F`, `+0x082C0`, `+0x083A0`, `+0x0FE00`, `+0x18800..0x189CF`, `+0x19810`.

### 4.4 Mechanical Shutter (`MSHUT`), EFCS / E-Shutter & Shutter Count `[反汇编][真机转储]`

- **Hardware Registers & Actuators**:
  - Dedicated Shutter/PWM/Solenoid MMIO bank **`0x7F039000..0x7F0390AC`** (listed at top of peripheral table `0x070D503C..0x070D5078`, accessed by **`0x067B72DA`**).
  - Dual curtain holding electromagnets **MG0 (`+0x58`)** and **MG1 (`+0x60`)** controlled by **`0x067B727E(mg_sel, on)`**, timed by SP804 **Timer 4** (`t1_us`, `eep_fix @ 0x0630AE64 = 512 µs`) and **Timer 6** (`t2_us`, `eep_fix @ 0x0630AE66 = 768 µs` + signed offset from `0x0657A3D8`) via `0x065B79F4`.
  - Motor drive & brake/coast control: **`0x067B718C(mode)`** (`1`=charge/cock, `2`=brake/coast), timer stop **`0x067B7246()`**; `eep_fix` flags `0x0630AE78` (dummy/sim flag = 0 on real HW) and `0x0630AE7C` (HW polarity bits `0&1 = 1`).
- **Two-Stage Driver & State Structs (`0x08AB0EB4`, `0x08AB0F8C`, `0x09048040`) `[反汇编]`**:
  - **`0x08AB0EB4`**: MSHUT state (`+0x01 u8` invalid/not-ready checked by `0x0657A470`, `+0x06 u8` error, `+0x09 u8` disabled, `+0x0C s32` stage counter, `+0x28 u32` active request ctx).
  - **`0x08AB0F8C`**: Low-level HW lockout state (`+0x03 u8` `fault_lockout`, checked by `0x067B0A18/30/40/66/78`).
  - **`0x09048040`**: Shared event buffer (`+0x00 u32` ev_type, `+0x08 u16` err, emitted by `0x0657A516`) + **`0x09048058`** (`8 × 16 B` worker queue slots for RTOS TIDs `163..170`, enqueued via `0x067AFA3C`).
  - **Stage 1 (`0x0657A54E`)**: Copies 12 B request, stores `ctx → [0x08AB0EB4+0x28]`, enqueues 5 workers (incl. W2 `0x067B013D` motor brake + ev=1, W3 `0x067B020B` drops MG0 on EFCS pre + ev=3, W4 `0x067B0319`, plus `0x067B09B3`).
  - **Stage 2 (`0x0657A618`)**: Copies 24 B arg to `0x09048010` (`0x09048040 - 0x30`), verifies `[0x08AB0EB4+6] == 0 && [0x08AB0EB4+0xC] >= 1`, increments stage, programs Timers 4 & 6 (`0x067B0366`), enqueues S2W1 (`0x067B03CF`) and S2W2 (`0x067B0433`).
  - **Emergency Stop (`0x067B0A18`)**: Calls `0x067B0A06` (`MG_ALL_OFF`) + `0x067B7246` (stop timer) and latches `*(u8 *)0x08AB0F8F = 1`.
  - **Boot Recovery**: On next power-on, `task67 (0x06705544 → 0x06708DD8 → 0x067AFE58)` automatically checks PI sensors and re-cocks closed curtains.
- **EFCS / Mechanical / Electronic Shutter Selection**: Debug-dumped as `unExecShutterMethod` (`0x066D301B`) and `eShutterType` (`0x066D328F`) in the still capture parameter block.
- **Shutter Count & Power-Cycle Count (`eep_ow_a` vs `[17] history`) `[反汇编]`**:
  - **`0x062BF004`** (`u32`, inside live `eep_ow_a + 0x1F004`): Active mechanical shutter actuation counter (`0x062BF000` base referenced at 11 sites including `0x0657A7E8` inside MSHUT!).
  - **`0x062BF010`** (`u32`, `eep_ow_a + 0x1F010`): Power-off counter incremented inside `0x066BFE9A` (`0x066BFEB8..0x066BFEC6`) when reason bit 0 is set.
  - **`[17] history` (`0x06320400..0x063503FF`, 192 KiB RAM mirror ↔ NAND SVA `0x40E60000`)**: Loaded by **`0x06832340`** and saved by **`0x068321F4`**; stores historical actuation/power/fault logs.

### 4.5 Hotshoe Flash (TTL / HSS / Sync / UART3 Protocol) `[反汇编][真机转储]`

All addresses in `/work/playground/Luminol/plugins/flash.c` were **100% independently confirmed** against `03_program.bin`:

- **Hardware Bus**: **PL011 UART3 (`0x7F053000`, GIC INTID 295)**, channel `3` passed to mutex/driver `0x0673697A(3)` inside RX handler **`0x064CB9E2`** (4-byte RX buffer `0x090C50D0`, state `0x08AB114C+4 == 2`) and TX driver **`0x064CBF9C`**.
- **Wire Protocol (4-byte Framed Packets)** `[反汇编]`:
  - **`0x064D189A` (`CMD 0x03`, standard TTL/M fire power)** & **`0x064D18D6` (`CMD 0x0A`, extended capability flash when `[0x090C51E8+0x12] bit0`)**:
    - Byte 0: `0x55` (sync header)
    - Byte 1: `0x03` or `0x0A` (command)
    - Byte 2: `ROR8(val, 1)` where `val = *(u8 *)0x090C5233` (`[0x090C5227 + 0x0C] = (power_code << 1) | hss_bit`) — encoded via `lsls r3, r1, #7; orr.w r1, r3, r1, lsr #1`!
    - Byte 3: `(Byte2 + cmd) & 0xFF` (additive checksum)
  - Background poller **`0x064D0F72`** (sole caller `0x064C63F8`): 9-state TBB FSM using `0x08AB1110` (`+0x00` rx_state, `+0x01` link_state `2=ready`, `+0x02` cmd_phase, `+0x04` busy) and hotshoe capabilities `0x090C51E8` (`+0x12` cap bits, `+0x15[7:6]` RC wireless).
- **Capture & TTL / HSS Runtime Control Structs**:
  - Flash master state: **`0x08B441EC`** (`+0x22B` mode `0=TTL, 3=Manual`, `+0x231` done, `+0x232` arm, `+0x233` ready, `+0x597` EXIF flash byte).
  - Fire/HSS timing config: **`0x090C4B54`** (`+0x06 u8` `hss_flag`, `+0x18 u32` fire pulse width).
  - Sequence & UI flags: `0x08CC1824` (UI flash cmd, low byte `> 4` = ext flash ON), `0x08B44210` (TTL pre-flash active), `0x08AAC2E4` (capture seq state: `3`=LV idle, `8`=TTL pre-flash, `9`=exposure), `0x08C9AA98` (diag handle: `0x000B`=TTL, `0x000C`=Manual), `0x08C9AAA4` (diag sent power).
  - Burst gating hooks verified in `03_program`: `0x06819028`/`0x066A29B4` (`BL 0x06844256`), `0x066A28F0` (`BL 0x066B1816`), `0x067207F4` (`BL 0x06514008`), `0x06720C46`/`0x067363DE`/`0x066D1B92` (`BL 0x06734A10`), `0x06710F66` (`BL 0x067708C6`).

---

## 5. Errata & Discrepancies Against Existing Repository Documentation `[反汇编]`

Every discrepancy below was directly proven against the decrypted V2.90 binaries:

| # | Document & Location | Existing Claim (Incorrect / Misleading) | Binary-Verified Ground Truth (`[反汇编]`) |
| :-: | :--- | :--- | :--- |
| **1** | `hardware-and-fw.md` §2.2 (L95–97) & `DECRYPTED_PRODUCTS_ANALYSIS.md` §3.3 (L114–120) | Labels `LOAD` header `w5` (`0x075BDE50`, `0x079EC6C4`, `0x07FB3DD0`) as module **"入口" (entry point)**. | `w5` is **`data_lma_start`** (copied `[w5..w6) → w3` by `0x06549440`). `LOAD` modules have **no entry point field**; they are statically linked overlays entered via RTOS task tables (`0x063Bxxxx`), direct `BL`s, and veneers. |
| **2** | `hardware-and-fw.md` §2.2 (L95–97) | Labels `0x0B147000` (`pb1`), `0x0B3C9000` (`pb3`), `0x0C11B000` (`pb5`) as **"BSS"**. | Those are **`data_vma_start` (`w3`)**. Actual `.bss` (`w1..w2`) begins at **`0x0B1CD014`** (`pb1`), **`0x0B3D4224`** (`pb3`), and **`0x0C127184`** (`pb5`). |
| **3** | `DECRYPTED_PRODUCTS_ANALYSIS.md` §2 (L48–51) | Calls `postboot1` **"Linux 侧 boot 程序"** and `postboot4` **"全 FF"** (`postboot2` "0x40 后全 FF"). | `postboot1` is purely **RTOS Thumb-2 GUI/EGL/OSD/FDL/HSP + linker veneers** (unrelated to Linux). Both `postboot2` and `postboot4` have valid 28-byte `"LOAD"` headers at `0x00..0x1B`, with `0xFF` starting at **`0x1C`**. |
| **4** | `hardware-and-fw.md` §2.2 (L96) | Claims `postboot3` tail `0x879F7900+` has **"5.17 MiB"** `0xFF` cave. | Unit confusion (decimal MB vs binary MiB): exact cave is `0x079F78E8..0x07EE7000` = `0x4EF718` = `5,175,064 B` = **`4.935 MiB`** (`5.175 MB`). |
| **5** | `hardware-and-fw.md` §6.5 (L233) | Claims `postboot1 @ 0x87311B00` maintains **"100+ 项导入表"** (import table). | `0x073111F0..0x07311E40` is an auto-generated **788-entry bidirectional ARM/Thumb-2 long-branch veneer island** (`460 → program`, `322 → postboot5`, `6 → postboot3`) bridging the `±16 MiB` `BL` range between `03_program` and `09_postboot5`. |
| **6** | `hardware-and-fw.md` §6.4 (L219) | Lists `rec_mode` 60 B/entry table at **`0x06E3B090`**. | `0x06E3B090..0x06E3B17F` has 0 pool refs and holds a separate lookup/tag table (`"FHD"`, `"HD"`, `"VGA"`, `"QHD"`). The **true 60 B/entry `rec_mode` table** starts at **`0x06E3B180`** (ref `0x0656E0D8`), **243 entries** (`0x06E3B180..0x06E3EA73`). |
| **7** | `hardware-and-fw.md` §6.4 (L220) | Lists `07_postboot3` `setInitVideoParam` at **`0x077C96B0`**. | `0x077C96B0` is **mid-function** (`ldr r0, [r7, #0x48]`). True function entry is **`0x077C95B4`** (`push.w {r0-r8, sb, sl, fp, lr}`), matching `vpatch-pitfalls.md` L110. |
| **8** | `hardware-and-fw.md` §1.2(5) (L59) | Calls **`0x865BC0BC`** a High-Res `ipu` **struct** containing `HandHeldModeSW` and 16 frame pointers. | `0x065BC0BC` is the ASCII debug `printf` format string **`"  ipu_in->InAdr_img11: "`** inside the `ipu_in` debug dumper (`0x065BBDD4..0x065BC400`; `"  ipu_in->HandHeldModeSW: "` is at `0x065BC2AC`), not a runtime struct address. |
| **9** | `registry/s5_v29.json` (L229–230) | Assigns `"domain": "program"` to `s5_var_batt_mv10 (0x062A9200)` and `s5_var_shutter_count (0x062BF004)`. | While numerically inside `0x06280000..0x07267000`, `0x062A0000..0x062BFFFF` is the **live NAND-backed `eep_ow_a` EEPROM RAM mirror** (mutated at runtime and flushed at shutdown), not static `03_program.bin` ROM bytes. |
| **10** | `VERIFIED_FACTS.md` §1, §2, §6 (L62–70, L139–142) | Claims **`0x8F000000..0x8F800000` is safe 8 MiB scratch RAM** and **`virtual == physical 处处成立`**. | **Dangerous outdated claim**: `0x0F000000..0x0FA00000` (`0x8F000000+`) is **`20_osdover.bin`** (10 MiB FDL font + EN string table @ `0x0F300000`) — writing there corrupts stock OSD. Furthermore, `0x0xxxxxxx` (Cached WBWA) vs `0x8xxxxxxx` (Uncached) differs in cacheability, and **Bank 1 DRAM** has NO low-VA mapping (`0x40000000..0x7FFFFFFF` is Device MMIO/SRAM; Bank 1 DRAM is exclusively **`0xC0000000..0xFFFFFFFF`**). |

# Panasonic LUMIX DC-S5 (MC801, V2.90) — Runtime State, Exposure Telemetry, Thermal/Battery, Playback, GUI State Machine & Touchscreen Manual

**Target Firmware**: Panasonic LUMIX DC-S5 (`MC801`, Firmware `V2.90`)  
**Analyzed Binaries**: `program.bin` (`0x06280000`), `postboot1.bin` (`0x07267000`), `postboot3.bin` (`0x07707000`), `postboot5.bin` (`0x07F07000`), `eep_ow_a.bin` (`0x062A0000`), `eep_fix.bin` (`0x06300000`), and live RAM dumps `s5_program_ram.bin` / `s5_postboot_ram.bin`.  
**Evidence Tag Legend**:
- `[反汇编]` — Directly verified from ARM/Thumb-2 disassembly and static `.rodata`/`.data` tables.
- `[真机转储]` — Directly observed in live camera RAM dump (`s5_program_ram.bin`).
- `[推测]` — Inferred from surrounding context or cross-module correlation (clearly bounded).

---

## 0. Executive Summary & Major Errata Discovered

This Wave-2 reverse-engineering audit maps five core runtime subsystems needed by Luminol plugins and diagnostic tools, and uncovers **five high-impact errata** in existing documentation ([SOC_HARDWARE_AND_MMIO_MANUAL.md](SOC_HARDWARE_AND_MMIO_MANUAL.md), [DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md](DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md), `playground/Luminol/registry/s5_v29.json`, and `playground/Luminol/docs/reference/hardware-and-fw.md`):

| # | Documented Claim (Erroneous) | Binary-Verified Ground Truth |
|---|---|---|
| **E1** | `0x066C1958` (`s5_fw_model_id_get`) returns hardware model ID (`0x70D5` = DC-S5) (`playground/Luminol/registry/s5_v29.json#L169`, `playground/Luminol/docs/reference/hardware-and-fw.md#L230`, [DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md](DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md#L247)). | `[反汇编]` `0x066C1958` is **`uint16_t gui_get_screen_state(void)`** reading `*(uint16_t*)0x08A9288C` (`OSDMD` screen state ID: `0x1001`=LiveView, `0x3001`=Playback, `0x7000`=Main Menu). `0x70D5` was merely whichever menu screen was open during probing. Real model ID getter (`MC801`) is `0x067FF130`. |
| **E2** | `I2C0 0x38` (7-bit `0x1C`) + `EXTI14` (`INTID 414`, ISR `0x0671D4D4`) is a *"Capacitive Touchscreen / Proximity Controller"* ([SOC_HARDWARE_AND_MMIO_MANUAL.md](SOC_HARDWARE_AND_MMIO_MANUAL.md#L140), [L435](SOC_HARDWARE_AND_MMIO_MANUAL.md#L435)). | `[反汇编]` Writes `reg 0x2A = 0x34/0x35` (`CTRL_REG1` Standby/Active), writes 3-axis offset calibration `reg 0x2F..0x31` from `0x062F906E`, and ISR `0x0671D4D4` reads 7 bytes from `reg 0x00` (`STATUS + X/Y/Z 16-bit`) into `0x08A9399C`. It is an **NXP MMA8451Q / MMA8452Q 3-Axis Accelerometer** (Electronic Level / Orientation), **NOT** a touchscreen. |
| **E3** | `I2C0 0x70` (7-bit `0x38`, `0x067710F6..1458`) is a *"Battery Fuel Gauge / EVF Eye-Sensor / Touch IC"* ([SOC_HARDWARE_AND_MMIO_MANUAL.md](SOC_HARDWARE_AND_MMIO_MANUAL.md#L437)). | `[反汇编]` Configures `0x41` (`MODE_CONTROL`), `0x42` (`ALS_PS_CONTROL`), `0x43` (`PS_CONTROL`), `0x4A` (`INTERRUPT`), `0x4B..4E` (`PS_TH/TL`) from `0x06319000`, reads 2-byte proximity counts, and sets `*(uint8_t*)0x08AA6E11`. It is a **ROHM RPR-0521RS Optical Proximity + ALS Sensor** (EVF Eye Sensor only), **NOT** a battery fuel gauge or touch controller. |
| **E4** | Capacitive touchscreen was misattributed to `I2C0` / `EXTI14` ([SOC_HARDWARE_AND_MMIO_MANUAL.md](SOC_HARDWARE_AND_MMIO_MANUAL.md#L295)). | `[反汇编]` The real touchscreen is on **I2C2 (`0x7F058200`, INTID 284)**, 8-bit address **`0x48`** (7-bit **`0x24`**, **Cypress TrueTouch Gen4/5/6 PIP protocol**), Power GPIO `0x7F081C34`, Reset GPIO `0x7F08280C`, IRQ GPIO `0x7F082810` wired to **EXTI4 (`0x7F085010`, INTID 404, ISR `0x0681D526`)**, exposing a live 22-byte struct at **`0x090CD4F4`** & **`0x08DBD28C`**. |
| **E5** | `s5_var_batt_mv10 (0x062A9200)` documented as battery voltage in 10 mV units (`playground/Luminol/registry/s5_v29.json#L229`). | `[反汇编][真机转储]` `0x06777876..787E` writes the **raw unscaled 10-bit SAR ADC Bank 0 ch 11 count (`0..1023`)** directly into `*(uint16_t*)0x062A9200` (`788` = `0x0314` in live dump). While numerically near `V_batt * 100` (~`7.88 V` for 2S Li-ion), it is an uncalibrated raw ADC count compared directly against `eep_fix` ADC tables (`0x06319440..0x0631953F`) minus `*(uint16_t*)0x062A9228`. |

---

## 1. Complete Exposure & Shooting Telemetry RAM Map + Getters

### 1.1 Architecture of Exposure & Settings State

Exposure and camera configuration telemetry spans **five primary runtime structures** in `program.bin` BSS plus the `postboot3` EXIF/MakerNote serializer and `postboot5` Wi-Fi Live View (`gWlv*`) mirror:

1. **`0x08B441EC`** `[反汇编]`: **Live Exposure / AE / ISO / Shutter / Flash / WB Runtime Block**. Contains both continuously updated live-view values (`+0x12C` Tv, `+0x50C` ISO) and shot-latched EXIF values (`+0x130` Tv, `+0x510` ISO) copied on shutter release by `0x067116E8`.
2. **`0x090C5D30`** `[反汇编]`: **Lens / Optical / Aperture / Focal Length Runtime Block**. Holds live aperture (`+0x348`), shot-latched aperture (`+0x34A`), max aperture (`+0x994`), lens attach flag (`+0x9A4`), and focal length (`+0x9D0`).
3. **`0x090C9408`** `[反汇编]`: **Active Shooting / Photo Style / WB / EV Compensation Parameter Block** (passed as `r5` to EXIF builder `0x067A2EE2`).
4. **`0x090C694C`** `[反汇编]`: **Exposure Program & Metering Mode Runtime Block** (passed via `[sp]` to `0x067A2EE2`).
5. **`0x08CC0DA0` & `0x08CC1DA0`** `[反汇编]`: **Core Camera Settings, Recording State, & Playback Metadata Mirror** (mirrored to/from `eep_ow` `0x062AF000..0x062B5FFF`).
6. **`0x0C11BE38` (`postboot5`)** `[反汇编]`: **`gWlv*` Live Telemetry Mirror** receiving camera state updates via `Netmw_set_cam_state` (`0x07F26E48..0x07F285AA`) for remaining shots, remaining video seconds, recording elapsed seconds, battery %, and temperature warning state.

---

### 1.2 EXIF / IFD0 / ExifIFD / MakerNote Serialization Pipeline (`postboot3` & `program`)

#### `postboot3` EXIF Table Structure (`16 bytes/entry`) `[反汇编]`
Every IFD table entry in `postboot3` `.data` has the layout:
```c
typedef struct {
    uint16_t tag;        // +0x00: TIFF/EXIF tag ID (e.g. 0x829A ExposureTime)
    uint16_t type;       // +0x02: TIFF type (2=ASCII, 3=SHORT, 4=LONG, 5=RATIONAL, 7=UNDEF, 10=SRATIONAL)
    uint32_t count;      // +0x04: Element count (0 = dynamic)
    uint32_t src_offset; // +0x08: Byte offset into EXIF snapshot struct (built by 0x067A2EE2)
    uint32_t getter_fn;  // +0x0C: Thumb function pointer (bit0=1) in postboot3
} pb3_exif_entry_t;      // sizeof == 0x10 [反汇编]
```

#### Key `postboot3` IFD Tables `[反汇编]`
- **JPEG IFD0 (19 entries)**: `0x0B3CC530..0x0B3CC65F` (`0x010F` Make -> `0x07804AA7`, `0x0110` Model -> `0x07804B07`, `0x0112` Orientation `off=0x00E2` -> `0x07804C97`, `0x0131` Software -> `0x078B25D9`, `0x0132` DateTime `off=0x01DA` -> `0x07804E2B`, `0x013B` Artist `off=0x02D0` -> `0x078B2533`, `0x8298` Copyright `off=0x0310` -> `0x078B2533`, `0x8769` ExifIFD ptr -> `0x07804999`, `0x8825` GPSIFD ptr -> `0x078049BB`, `0xC6D2`/`0xC6D3` Panasonic Title/Baby -> `0x07804C97` / `0x078B263F`).
- **RW2 IFD0 & ExifIFD**: `0x0B3CCAA0..0x0B3CCE3F`. Key exposure/shooting ExifIFD entries:

| Table Addr | EXIF Tag | Field Name | Type | `src_offset` (in `r4`) | Getter (`postboot3`) | Source RAM in `0x067A2EE2` |
|---|---|---|---|---|---|---|
| `0x0B3CCBA0` | `0x829A` | `ExposureTime` | RATIONAL(5) | `0x0098` | `0x07805015` | `*(u32*)(0x08B441EC + 0x130)` `[反汇编]` |
| `0x0B3CCBB0` | `0x829D` | `FNumber` | RATIONAL(5) | `0x0000`* | `0x07804867` | Derived from `[r4+0xA0]` (`0x090C5D30 + 0x34A`) `[反汇编]` |
| `0x0B3CCBC0` | `0x8822` | `ExposureProgram` | SHORT(3) | `0x0120` | `0x07804CF9` | `*(u8*)(0x08B441EC + 0x59D)` `[反汇编]` |
| `0x0B3CCBD0` | `0x8827` | `ISOSpeedRatings` | SHORT(3) | `0x0008`* | `0x07804867` | `0x064A392E(*(u8*)(0x08B441EC + 0x520))` `[反汇编]` |
| `0x0B3CCBE0` | `0x8830` | `SensitivityType` | SHORT(3) | `0x00B8` | `0x07804C97` | SensitivityType constant (`3` = SOS) `[反汇编]` |
| `0x0B3CCBF0` | `0x8831` | `StandardOutputSensitivity` | LONG(4) | `0x00AC` | `0x07804C97` | `*(u32*)(0x08B441EC + 0x510)` (Applied ISO) `[反汇编]` |
| `0x0B3CCC80` | `0x9204` | `ExposureBiasValue` | SRATIONAL(10) | `0x001C`* | `0x07804867` | `[r4+0xC0]/[r4+0xC4]` via `0x064A4ED4(0x090C9408)` `[反汇编]` |
| `0x0B3CCC90` | `0x9205` | `MaxApertureValue` | RATIONAL(5) | `0x0024`* | `0x07804867` | `[r4+0xA2]` (`0x090C5D30 + 0x994`) `[反汇编]` |
| `0x0B3CCCA0` | `0x9207` | `MeteringMode` | SHORT(3) | `0x00BC` | `0x07804C97` | `0x090C694C + 0x7F8` mapped to EXIF `{2,3,5,255}` `[反汇编]` |
| `0x0B3CCCB0` | `0x9208` | `LightSource` | SHORT(3) | `0x00BA` | `0x07804C97` | `*(u16*)(0x08B441EC + 0x1F6)` `[反汇编]` |
| `0x0B3CCCC0` | `0x9209` | `Flash` | SHORT(3) | `0x011E` | `0x07804CF9` | `*(u8*)(0x08B441EC + 0x22F)` & `+0x232` `[反汇编]` |
| `0x0B3CCCD0` | `0x920A` | `FocalLength` | RATIONAL(5) | `0x002C`* | `0x07804867` | `*(u16*)(0x090C5D30 + 0x9D0) * 10` (`[r4+0xA6]`) `[反汇编]` |
| `0x0B3CCCE0` | `0x927C` | `MakerNote` | UNDEF(7) | `0x000C` | `0x07804999` | Panasonic MakerNote switch (`0x067A3B28`) `[反汇编]` |
| `0x0B3CCD30` | `0xA001` | `ColorSpace` | SHORT(3) | `0x0038`* | `0x07804867` | `1`=sRGB, `0xFFFF`=Uncalibrated/AdobeRGB (`[r4+0x9C]`) `[反汇编]` |
| `0x0B3CCDB0` | `0xA402` | `ExposureMode` | SHORT(3) | `0x01FC` | `0x07804C97` | Auto / Manual / AutoBracket `[反汇编]` |
| `0x0B3CCDC0` | `0xA403` | `WhiteBalance` | SHORT(3) | `0x0040`* | `0x07804867` | `0`=Auto, `1`=Manual (`0x090C9408 + 0x4B`) `[反汇编]` |
| `0x0B3CCDE0` | `0xA405` | `FocalLengthIn35mmFilm` | SHORT(3) | `0x00A8` | `0x07804C97` | `0x067A2E2A(type, 0x090C9408)` `[反汇编]` |
| `0x0B3CCE10` | `0xA408` | `Contrast` | SHORT(3) | `0x0121` | `0x07804CF9` | Mapped from `0x090C9408 + 0x52` `[反汇编]` |
| `0x0B3CCE20` | `0xA409` | `Saturation` | SHORT(3) | `0x0123` | `0x07804CF9` | Mapped from `0x090C9408 + 0x54` `[反汇编]` |
| `0x0B3CCE30` | `0xA40A` | `Sharpness` | SHORT(3) | `0x0122` | `0x07804CF9` | Mapped from `0x090C9408 + 0x53` `[反汇编]` |

*\*Note: Entries using generic getter `0x07804867` read from a pre-converted EXIF rational/short staging sub-struct populated from the `r4` snapshot struct (`0x067A2EE2`).*

---

### 1.3 Master Exposure & Shooting Telemetry RAM Map (`program.bin` & `postboot5`)

All addresses below are directly binary-verified `[反汇编]` (plus `[真机转储]` where live-checked):

| Parameter | RAM Address | Type | Encoding / Units | Getter / Setter / Latch Function |
|---|---|---|---|---|
| **Shutter Speed (Live Tv)** | `0x08B44318` (`0x08B441EC + 0x12C`) `[反汇编]` | `uint32_t` | Encoded rational (`0x07805014`): if `bit31==1`, `(val & 0x3FFFFFFF) / 10` sec (long exp); if `bit31==0`, `10 / (val & 0x3FFFFFFF)` sec (e.g., `1000` = `1/100 s`, `10000` = `1/1000 s`). | Latched to `+0x130` by `0x067116E8` `[反汇编]` |
| **Shutter Speed (Applied/EXIF Tv)** | `0x08B4431C` (`0x08B441EC + 0x130`) `[反汇编]` | `uint32_t` | Same as `+0x12C`. Decoded by `postboot3 @ 0x07805014`. | Written by `0x067116E8`; read by `0x067A2F70` `[反汇编]` |
| **Aperture (Live F-number / Av)** | `0x090C6078` (`0x090C5D30 + 0x348`) `[反汇编]` | `uint16_t` | Encoded APEX/Av value (copied to `+0x34A` on capture). | Latched by `0x06711702` `[反汇编]` |
| **Aperture (Applied/EXIF F-number)** | `0x090C607A` (`0x090C5D30 + 0x34A`) `[反汇编]` | `uint16_t` | Only valid when `*(u8*)(0x090C5D30 + 0x9A4) != 0` (lens attached). | Read by `0x067A2FB8` (`-> [r4+0xA0]`) `[反汇编]` |
| **Aperture (AE Target Av)** | `0x08B44324` (`0x08B441EC + 0x138`) `[反汇编]` | `uint16_t` | AE-computed Av value stored to EXIF snapshot `[r4+0xA4]`. | Read by `0x067A2FD4` `[反汇编]` |
| **Lens Max Aperture** | `0x090C66C4` (`0x090C5D30 + 0x994`) `[反汇编]` | `uint16_t` | Max open aperture reported by L-mount lens. | Read by `0x067A2FC2` (`-> [r4+0xA2]`) `[反汇编]` |
| **Lens Attached Flag** | `0x090C66D4` (`0x090C5D30 + 0x9A4`) `[反汇编]` | `uint8_t` | `0` = no electronic lens, `1` = L-mount lens communicating. | Read by `0x067A2FB0` `[反汇编]` |
| **Focal Length (Raw mm)** | `0x090C6700` (`0x090C5D30 + 0x9D0`) `[反汇编]` | `uint16_t` | Millimeters (`* 10` for EXIF `0x920A` numerator/10; 35mm equiv via `0x067A2E2A`). | Read by `0x067A3026` `[反汇编]` |
| **ISO (Live Applied ISO)** | `0x08B446F8` (`0x08B441EC + 0x50C`) `[反汇编]` | `uint32_t` | Direct numeric ISO (e.g., `100`, `640`, `4000`, `51200`). | Latched to `+0x510` by `0x067116F8` `[反汇编]` |
| **ISO (Shot-Latched / EXIF SOS)** | `0x08B446FC` (`0x08B441EC + 0x510`) `[反汇编]` | `uint32_t` | Direct numeric ISO (EXIF `0x8831` `StandardOutputSensitivity`). | Written by `0x067116FC`; read by `0x067A300C` `[反汇编]` |
| **ISO Step Index (Set/AE Index)** | `0x08B4470C` (`0x08B441EC + 0x520`) `[反汇编]` | `uint8_t` | `0..0x2A` (43 steps, 1/3 EV): `0x64A392E(idx)` maps `0->50, 1->64, 2->80, 3->100, 4->125, 5->160, 6->200, 7->250, 8->320, 9->400, 10->500, 11->640, 12->800, 13->1000, 14->1250, 15->1600, 16->2000...` | Converter `0x064A392E(uint8_t idx)` `[反汇编]` |
| **Live AE Exposure Deviation** | `0x08B44266` (`0x08B441EC + 0x7A`) `[反汇编]` | `int16_t` | Live AE exposure deviation (`target_bv - measured_bv`, signed 1/256 EV units, computed at `0x067117EC..0x067117F8`). Companion: `*(u16*)0x08A948B4` (metered BV) & `*(s16*)0x08A948B6` (AE bias from `+0x70`). | Written by `0x067117F8` `[反汇编]` |
| **Exposure Compensation (EV)** | `0x090C9611` (`0x090C9408 + 0x209`) `[反汇编]` | `uint8_t` | Index `0..12` decoded by `0x064A4ED4` into signed `1/256 EV` fixed-point (`-0x100, -0xD5, -0xAB, -0x80, -0x55, -0x2B, 0, +0x2B, +0x55, +0x80, +0xAB, +0xD5, +0x100` = `-1.0..+1.0 EV` in 1/3 EV steps; multiplied by `100 >> 8` at `0x067A2FE6` for EXIF `ExposureBiasValue` `num/100`). | Decoder `0x064A4ED4(0x090C9408)` `[反汇编]` |
| **Metering Mode** | `0x090C7144` (`0x090C694C + 0x7F8`) `[反汇编]` | `uint8_t` | Internal enum mapped in `0x067A30D0..0x067A30F2`: `0` -> EXIF `3` (Spot), `2` -> EXIF `5` (Multi-pattern), `3` -> EXIF `255` (Highlight-weighted, `[r4+0xBE]=1`), other -> EXIF `2` (Center-weighted). | Read by `0x067A30D0` `[反汇编]` |
| **Exposure / Dial Mode (Active)** | `0x08CC1820` (`0x08CC0DA0 + 0xA80`) `[反汇编]` | `uint8_t` | Active shooting/recording mode (P/A/S/M/iA/C1/C2/C3/Creative Video/S&Q). Also mirrored at `0x090C694C + 0x00` (`u8`: `2/0x41/0x42/0x43` = Manual/C-modes at `0x067A319E`) and `0x08B441EC + 0x59D` (`ExposureProgram`). | Read by `0x066B1904` / `0x066B232E` / `0x068B8930` `[反汇编]` |
| **Physical Mode Dial (Raw)** | `0x08E21130` `[反汇编]` | `uint16_t` | Raw ADC / switch-decoded dial state (`0x065439EA` / `0x06543F04`), packed into `0x08CA9624` (`+0x3E` / `+0x30`). | Read by `0x06545256` / `0x065452D0` `[反汇编]` |
| **Drive Mode** | `0x08CA9654` (`0x08CA9624 + 0x30`) `[反汇编]` | `uint32_t` bitfield | `bits [7:4]` = Drive dial position (`ubfx r2, r0, #4, #4` at `0x066432A0`). Sub-mode table `0x06F0FE9C[0..6]` = `{8, 7, 10, 9, 1, 6, 2}` dispatched via `0x0645A224`. | Setter `0x06643278(dial, sub)` `[反汇编]` |
| **Focus Mode (AF-S / AF-C / MF)** | `0x08CA967C` `[反汇编]` | `struct` | Driven by 3-way hardware lever GPIOs `0x7F080C2C / 0x7F080C30 / 0x7F080C34` (active-low -> input packet `+0x1B` -> `0x08CA967C`). | Polled into `0x08CA967C` (`0x0663C7B4..0x06641234`) `[反汇编]` |
| **Aspect Ratio** | `0x08CC182E` (`0x08CC0DA0 + 0xA8E`) `[反汇编]` | `uint16_t` | Aspect ratio enum (`3:2`, `4:3`, `16:9`, `1:1`, `65:24`, `2:1`). Triggers picture-size recalculation via `0x067E6120`. | Setter `0x067E6A3A(ctx, aspect)` `[反汇编]` |
| **Image Size (L / M / S)** | `0x08CC1828` (`0x08CC0DA0 + 0xA88`) `[反汇编]` | `uint16_t` | Picture size enum computed from `(quality, aspect)`. | Updated by `0x067E6A7A` `[反汇编]` |
| **Image Quality (RAW / Fine / Std)** | `0x08CC182A` (`0x08CC0DA0 + 0xA8A`) `[反汇编]` | `uint8_t` | Quality enum (`RAW`, `RAW+Fine`, `RAW+Std`, `Fine`, `Std`). Persisted to `eep_ow` `0x062AF0E7` (still) / `0x062AFD46` (alt) and mirrored at `0x08CC4B67` (`+0x3DC7`) / `0x08CC57C6` (`+0x4A26`). | Sync setter `0x0645D03E(qual, persist)` `[反汇编]` |
| **Color Space (sRGB / AdobeRGB)** | `0x090C9408` via `0x0659A170(1)` `[反汇编]` | `uint32_t` | In `0x067A2F8C..0x067A2FA6`: `0x0659A170(1) == 0x400` -> `[r4+0x9C] = 1` (**sRGB**), else `2` (**AdobeRGB**, EXIF `0xA001 = 0xFFFF`). For video (`r6=2/3`), `0x067204AA() == 0` -> `1` else `2`. | Getter `0x0659A170(1)` / `0x067204AA()` `[反汇编]` |
| **White Balance Mode** | `0x090C9453` (`0x090C9408 + 0x4B`) `[反汇编]` | `uint8_t` | Internal WB mode (`+0x4B`; sub-mode at `+0x4C` mapped via `tbb` at `0x067A312A` to MakerNote `0x1000`, `0x1020`, `0x2010..2012`, `0x4001/4002`, `0x8000`, `0xF000`, `0x10E1`). LightSource at `0x08B443E2` (`+0x1F6`). | Read by `0x067A3116..0x067A31EC` `[反汇编]` |
| **WB Shift (A–B / G–M)** | `0x090C9412` (`+0x0A`, `s16`) & `0x090C9414` (`+0x0C`, `s16`) `[反汇编]` | `int16_t` | Set WB shift A–B (`+0x0A`) and G–M (`+0x0C`). Shot/live applied shift bytes at `0x08B443E6` (`+0x1FA`, `s8`) and `0x08B443E7` (`+0x1FB`, `s8`). | Read by `0x067A3102..0x067A314C` `[反汇编]` |
| **Photo Style ID** | `0x08CC1864` (`0x08CC0DA0 + 0xAC4`) `[反汇编]` | `uint8_t` | Active Photo Style ID (Standard, Vivid, Natural, L.ClassicNeo, Flat, Landscape, Portrait, Monochrome, L.Monochrome, L.Monochrome D, Cinelike D2, Cinelike V2, Like709, V-Log, My Photo Style). Also mirrored at `0x090C9462` (`0x090C9408 + 0x5A`). | Read by `0x066AE6FE` & `0x068B8900` `[反汇编]` |
| **Photo Style Tuning Params (7+ bytes)** | `0x090C945A..0x090C9460` (`0x090C9408 + 0x52..0x58`) `[反汇编]` | `uint8_t[7]` | Copied in `0x067A2F0C..0x067A2F26` into EXIF/MakerNote: `+0x52` Contrast, `+0x53` Sharpness, `+0x54` Noise Reduction, `+0x55` Saturation, `+0x56` Hue (`CHROMA_PHASE`), `+0x57` Mono Filter (`FILTER`), `+0x58` Grain Effect (`GRAIN_EFFECT`). In `postboot1` RAW-dev `MakeYCParam` (`0x07441CC4..0x0744225C`), companion fields are `M_FILMMODE_ADJ_COLOR_NOISE`, `ucHilightShadow_Hilight`, `ucHilightShadow_Shadow`, `ucIContrast`. | Read by `0x067A2F0C..0x067A2F26`; `postboot1` setters `0x07441D64..0x074422B0` `[反汇编]` |
| **Active Recording State (Primary)** | `0x08CC18D8` (`0x08CC0DA0 + 0xB38`), `0x08CC1E13` (`0x08CC1DA0 + 0x73`), `0x08CC1E14` (`+0x74`), `0x08CD951C` (bit 9) `[反汇编]` | `uint8_t` / `uint16_t` | `0x066B27A4` returns `*(u8*)0x08CC1E13 != 0`; `0x066B27B4` returns `(*(u8*)0x08CC18D8 \|\| *(u8*)0x08CC1E14)`; `0x066B27CE` returns `*(u8*)0x08CC1E14 != 0`; `0x066B27DE(mode)` aggregates busy/rec state for `commit_ui`. `0x0667BB1C` tests `(*(u16*)0x08CD951C & 0x0200) != 0` (active video recording). | Getters `0x066B27A4`, `0x066B27B4`, `0x066B27CE`, `0x066B27DE`, `0x0667BB1C` `[反汇编]` |
| **Remaining Still Count (`gWlv`)** | `0x0C11BEA4` (`0x0C11BE38 + 0x6C`, active slot) & `0x0C11BF30` (`+0xF8`, `u32[2]` Slot 1/2) `[反汇编]` | `uint32_t` | Active remaining shots (`gWlvRemain`) and per-slot `gWlvSdRemainNum[0..1]` updated by `postboot5 @ 0x07F26F1C` & `0x07F283EA`. | `Netmw_set_cam_state` (`0x07F26F1C`, `0x07F283E6`) `[反汇编]` |
| **Remaining Video Seconds (`gWlv`)** | `0x0C11BF38` (`u32[2]` Slot 1/2) `[反汇编]` | `uint32_t` | Per-slot remaining video recording seconds (`gWlvSdRemainTime[0..1]`), updated at `0x07F28406..0x07F28422` (active `gWlvVideoRemainTime` in same `0x0C11BE38` struct). | `Netmw_set_cam_state` (`0x07F28406`) `[反汇编]` |
| **Video Rec State & Elapsed Seconds (`gWlv`)** | `0x0C11BEAC` (`0x0C11BE38 + 0x74`, rec state) & `[ip]` at `0x07F2EC7C` (`gWlvVideoRecTime`) `[反汇编]` | `uint32_t` | `gWlvVideoRecState` (`0`=OFF, cleared on battery undercut at `0x07F26F0C`); `gWlvVideoRecTime` in integer seconds (`Set/Get gWlvVideoRecTime=%d[sec]` at `0x07F2EC7C..0x07F2EC90`). | `0x07F26F0A`, `0x07F2EC7C` `[反汇编]` |

#### Exact Shutter Speed Decoding Helper (`postboot3 @ 0x07805014`) `[反汇编]`
```c
// Reads live shutter (0x08B44318) or shot-latched shutter (0x08B4431C)
void s5_decode_shutter(uint32_t raw, uint32_t *num, uint32_t *den) {
    uint32_t mag = raw & 0x3FFFFFFFu;
    if (raw & 0x80000000u) {
        *num = mag; *den = 10;   // Long exposure: e.g. mag=25 -> 2.5 sec
    } else {
        *num = 10;  *den = mag;  // Fractional:    e.g. mag=1000 -> 10/1000 = 1/100 sec
    }
}
```

---

## 2. Thermal (NTC) & Battery Telemetry

### 2.1 SAR ADC Hardware Architecture `[反汇编]`

Function `0x0659EF6C` (and single-channel reader `0x0659EF10(ch, bank, &out_u16)`) controls **three 10-bit SAR ADC banks** (`0..1023`):

| ADC Bank | MMIO Base | Channel Mask (`+0x0C`) | Channel Count (`+0x08`) | Known Channels Verified `[反汇编]` |
|---|---|---|---|---|
| **Bank 0** | `0x7F030000` | `0x0FFF` | `12` (`0..11`) | **ch 3**: Aux/AC coupler detect (`0x064493AA` -> `0x062A9218`); **ch 7**: Battery Grip ID/NTC (`0x062A922E`); **ch 8**: Battery Grip voltage (`0x062A922C`); **ch 11**: Main Body Battery voltage (`0x062A9200`). |
| **Bank 1** | `0x7F031000` | `0x007F` | `7` (`0..6`) | System / dial / thermistor analog channels. |
| **Bank 2** | `0x7F032000` | `0x000F` | `4` (`0..3`) | Lens/mount/auxiliary analog channels. |

---

### 2.2 Thermal (NTC) Sensors, Thresholds & Overheat State Machine `[反汇编][真机转储]`

#### Key Discovery on ADC-to-Celsius Conversion
In Panasonic's DC-S5 firmware, **no ADC-to-°C lookup table is used by the runtime overheat monitor**. All thermal logic compares **raw 10-bit NTC thermistor ADC values directly** (negative temperature coefficient: **lower ADC value = hotter temperature**). Even Panasonic's own factory diagnostic screen (`postboot1 @ 0x073602CC..0x07360334`) displays the thermistor reading verbatim as **`Thermistor: XXXX (HEX)`** from `*(uint16_t*)(r5 + 0xDC)`.

#### The 3 Live Thermistor RAM Addresses & Filter Pipeline
Pointer table **`0x06F1C87C[0..2]`** `[反汇编]` lists the three monitored NTC sensor RAM slots (all within the `0x08C9A198` Sub-CPU / Sensor Telemetry Block):

| Sensor Index | Live RAM Address | Offset from `0x08C9A198` | Shutdown Thresh (`eep_ow`, live) | Warning Thresh (`eep_ow`, live) | Cooldown Thresh (`eep_ow`, live) | Latch Bits (`0x08AA7A6E`) |
|---|---|---|---|---|---|---|
| **Sensor 0** (Main SoC / Image Sensor `[推测]`) | **`0x08C9A3FC`** `[反汇编]` | `+0x264` | `*(u16*)0x062A9344` = **`169`** (`0x00A9`) `[真机转储]` | `*(u16*)0x062A9340` = **`173`** (`0x00AD`) `[真机转储]` | `*(u16*)0x062A9348` = **`175`** (`0x00AF`) `[真机转储]` | Shut `0x001`, Warn `0x010`, Cool `0x100` |
| **Sensor 1** (Board / Power / Battery `[推测]`) | **`0x08C9A42C`** `[反汇编]` | `+0x294` | `*(u16*)0x062A9346` = **`257`** (`0x0101`) `[真机转储]` | `*(u16*)0x062A9342` = **`260`** (`0x0104`) `[真机转储]` | `*(u16*)0x062A934A` = **`263`** (`0x0107`) `[真机转储]` | Shut `0x002`, Warn `0x020`, Cool `0x200` |
| **Sensor 2** (Board / Shutter / Grip `[推测]`) | **`0x08C9A42A`** `[反汇编]` | `+0x292` | `*(u16*)0x062A9346` = **`257`** (`0x0101`) `[真机转储]` | `*(u16*)0x062A9342` = **`260`** (`0x0104`) `[真机转储]` | `*(u16*)0x062A934A` = **`263`** (`0x0107`) `[真机转储]` | Shut `0x004`, Warn `0x040`, Cool `0x400` |

*Note: `0x06449840` also applies a 2-stage 24-sample moving average filter (`0x064493C0`, buffers at `0x090C580C`, `+0x48`, `+0x90`, `+0xD8`) to Sensor 0 (`0x08C9A3FC`) and Sensor 1 (`0x08C9A42C`), comparing against `*(u16*)0x062A9352` and `*(u16*)0x062A9354` (`+ [0x08AB1218 + 0x1A]`) to send thermal alert `0x0401` via `0x06448CAA` `[反汇编]`. Sensor 1/2 fallback defaults are also written at `0x0670EE4A..0x0670EE4E` from `0x0630CA60..0x0630CA9A` `[反汇编]`.*

#### Overheat State Machine (`0x06854DE4`, `0x06854E36`, `0x06854EFA`) `[反汇编]`
- **Init (`0x06854DE4`)**: Populates a 9-entry × 8-byte descriptor table at **`0x08D0CBAC`**:
  ```c
  typedef struct {
      uint16_t *thresh_ptr;  // +0x00: Pointer into 0x062A9340..0x062A934A
      uint16_t  status_bit;  // +0x04: 0x001/0x010/0x100 (S0), 0x002/0x020/0x200 (S1), 0x004/0x040/0x400 (S2)
      uint16_t  debounce;    // +0x06: Consecutive trigger counter (must reach *(u16*)0x062A9350 == 5)
  } s5_therm_entry_t;        // 9 entries at 0x08D0CBAC [反汇编]
  ```
- **State Block (`0x08AA7A62`)** `[反汇编]`:
  - `+0x00` (`u8`): `force_trigger_flag` (getter `0x06854EE6`, setter `0x06854EF2` called from `0x064495F8`).
  - `+0x02` (`u16`): `tick_counter` (wraps mod `100` (`0x64`) — sensors are evaluated every 100 ticks!).
  - `+0x04` (`u16`): `cur_bits` (instantaneous triggered bits).
  - `+0x06` (`u16`): `prev_bits` (last reported bits).
  - `+0x08` (`u16`): `warning_code` (returned when any warning bit `0x070` rises).
  - `+0x0C` (`u16`): `latched_flags` (`0x007`=shutdown, `0x070`=warning, `0x700`=cooldown; cleared only when all 3 cooldown bits `0x700` are set!).
- **Comparison Direction (`0x06854E76..0x06854E98`)**:
  - Shutdown (`r1==0`) & Warning (`r1==1`): triggers when **`adc_val < *thresh_ptr`** (hotter than threshold) for `5` consecutive checks (`*(u16*)0x062A9350`).
  - Cooldown (`r1==2`): triggers when **`adc_val > *thresh_ptr`** (cooled below hysteresis threshold).
- **GUI Notification & Shutdown Dispatch (`0x067F3B54..0x067F3B8C`)**:
  - Poller calls `ret = 0x06854E36()`. If `ret != 0`, stores `ret` to `*(uint16_t*)0x08AA7E9E` and posts to GUI queue **`0x115`** via `0x067EA590`:
    - If `ret == 0xFFFF` (any shutdown bit `0x007` newly set): posts **`0x0011F316`** (**Critical Thermal Shutdown!**).
    - Otherwise (warning bit `0x070` newly set): posts **`0x0011F311`** (**`NOTIFY_OVERHEAT` Warning**).
- **Factory Test Injector (`NOTIFY_OVERHEAT`, `keyevent_tbl[111]` -> `0x06643AC0`)** `[反汇编]`:
  - Accepts level `0..10`: `1..7/9` inject `0x0011F311` with payload from `0x06F10010[level]`; `8` injects `0x0011F315`; `10` injects `0x0011F316` (shutdown).
- **Native Overheat OSD Messages (`0x06774744..0x0677478A`)** `[反汇编]`:
  - `0x0197` (3000 ms heat warning toast), `0x0198` (`OSDMSG_HEAT_DETECT_FORBID`, 5000 ms), `0x0210` (`OSDMSG_HEAT_DETECT_FORBID_6K`, 5000 ms), `0x0211` (`OSDMSG_HEAT_DETECT_FORBID_PREREC`).
- **Wireless Live View Mirror (`postboot5`)**: `gWlvTemperature` (`0x07F280FC`) & `gWlvTemperatureDisable` (`0x07F27FD4`).

---

### 2.3 Battery & Grip Telemetry (`0x062A9200..0x062A9234`, `0x08A9DAEC`, `0x08A9DA74`) `[反汇编][真机转储]`

#### Live RAM & Calibration Variables
| Address | Type | Live Dump Value (`s5_program_ram.bin`) | Description & Writer |
|---|---|---|---|
| `0x062A9200` | `uint16_t` | `788` (`0x0314`) `[真机转储]` | **Main Body Battery raw 10-bit ADC** (Bank 0 ch 11, `0..1023`). Written by `0x06777878` & `0x0653EE8C` `[反汇编]`. |
| `0x062A9216` | `uint16_t` | `2` (`0x0002`) `[真机转储]` | **Active Battery Level / Bar State** (`0`=AC/DC, `1`=Full/100%, `2`=3 bars/75%, `3`=2 bars/50%, `4`=1 bar/20%, `5`=Low/5%, `6`=Critical, `7`=Undercut). Mirrored from `*(u8*)0x08A9DAF8` at `0x06777816` `[反汇编]`. |
| `0x062A9218` | `uint16_t` | `514` (`0x0202`) `[真机转储]` | **Aux / AC Coupler Sense ADC** (Bank 0 ch 3 via `0x064493AA`, written at `0x06777890`). If `> *(u16*)0x063190EC` (`963`), camera reports external AC/DC power (`200`) `[反汇编]`. |
| `0x062A921C` | `uint16_t` | `0` (`0x0000`) `[真机转储]` | **Battery Type / Grip Chemistry Flags** (bit 0 = body battery type, bit 1 = grip battery type; selects active 64-byte voltage LUT via `0x06777E92`) `[反汇编]`. |
| `0x062A9228` | `uint16_t` | `0` (`0x0000`) `[真机转储]` | **Load Voltage-Drop Compensation Offset** subtracted from every ADC threshold before comparison (`0x067777EE`, `0x067778A6`) `[反汇编]`. |
| `0x062A922C` | `uint16_t` | `0` (`0x0000`, no grip) `[真机转储]` | **Battery Grip (`DMW-BGS5`) raw 10-bit ADC** (Bank 0 ch 8, written at `0x06777842`) `[反汇编]`. |
| `0x062A922E` | `uint16_t` | `1023` (`0x03FF`, open) `[真机转储]` | **Battery Grip ID / Thermistor raw 10-bit ADC** (Bank 0 ch 7, written at `0x06777872`) `[反汇编]`. |
| `0x08A9DAEC` | `struct` | BSS | **Battery State Machine Block**: `+0x0C` (`0x08A9DAF8`, `u8`) bar level `0..7`; `+0x2A` (`u16`) active `max(body_adc, grip_adc)`; `+0x3C..+0x48` pointers to selected `eep_fix` threshold LUTs `[反汇编]`. |
| `0x08A9DA74` / `0x08A9DAAC` | `struct` | BSS | **Smart Battery (`DMW-BLK22`) / Grip Auth & Status Block** (`0x067158D4`, `0x06735490..0x06735526`). Detects grip/door GPIOs `0x7F080408` (bit 4, active-low -> `0x08C9A198+0x2D4`) & `0x7F08040C` (bit 4 -> `+0x2D6`). |
| `0x0C11BE55` / `0x0C11BE56` | `uint8_t` | `postboot5` BSS | **`gWlvBattPer`** (`0x0C11BE38 + 0x1D`, body 0..100%) and **`gWlvBattGripPer`** (`0x0C11BE38 + 0x1E`, grip 0..100%), updated at `0x07F28424..0x07F28432` `[反汇编]`. |

#### `eep_fix` Battery ADC Threshold LUTs (`0x06319420..0x0631953F`) `[反汇编]`
- **Percentage Bar Thresholds (`0x06319420`)**: Falling `[79, 59, 39, 19, 4]` and Rising `[84, 64, 44, 24, 9]` (80/60/40/20/5% with 5% hysteresis).
- **4 Chemistry/Mode 64-byte ADC LUTs** (`0x06319440`, `0x06319480`, `0x063194C0`, `0x06319500`, first 6 `uint16_t` = Bar 4/3/2/1/Low/Cut ADC counts):
  - `0x06319440` (Standard Body): `[795, 764, 730, 698, 642, 611]` (note: live dump `788` falls between `795` and `764` -> **Level 2 = 75%**, matching live `*(u16*)0x062A9216 == 2`!).
  - `0x06319480`: `[759, 728, 708, 682, 647, 621]`.
  - `0x063194C0`: `[804, 773, 742, 712, 676, 656]`.
  - `0x06319500`: `[759, 732, 712, 691, 671, 656]`.
- **Native Percentage Getter (`0x06777DD8(uint8_t *out_pct)`)** `[反汇编]`:
  - Returns `0` and writes `*out_pct`: `200` (`0xC8`) if AC/DC (`0x062A9218 > 963` or `level == 0`), `100` (`level == 1`), `75` (`level == 2`), `50` (`level == 3`), `20` (`level == 4`), `5` (`level >= 5`).
- **Approximate Voltage Scaling**: For the 2S Li-ion `DMW-BLK22` (nominal `7.2 V`, full `8.4 V`, empty `6.0 V`), `611..795` ADC counts span `~6.1 V..8.0 V` (~**`10.0 mV / LSB`** under load `[推测]`, consistent with live dump `788` ≈ `7.88 V`).

---

## 3. Playback State & Active File Path

### 3.1 Detecting Active Playback `[反汇编]`

Three independent binary-verified flags report whether Playback mode is active:

| Check | RAM Address / Function | Condition for Playback Active |
|---|---|---|
| **Primary GUI Screen Check** | `0x066C1970()` (`gui_is_playback`) reading `*(uint16_t*)0x08A9288C` `[反汇编]` | `== 0x3001` (Single Playback; `0x3000..0x3FFF` covers all Playback sub-screens such as Zoom, Multi-index, Delete, Rating, RAW Dev). |
| **Live View / Display Pipeline Mode** | `*(uint8_t*)0x08AA0CA7` (`0x08AA0C90 + 0x17`) `[反汇编]` | `== 2` (checked at `0x066AE6F6`: selects Playback HUD path vs Live View HUD path). |
| **Playback Subsystem State** | `0x0669BDC0()` reading `*(uint8_t*)0x08AA0A1F` (`0x08AA0A1C + 3`) `[反汇编]` | `== 2` (active playback session; `0x0669BE10` switches on `0, 1, 2, 3`). |

---

### 3.2 Currently Displayed Playback File Index, Count, Slot & DCF Numbers (`program.bin`) `[反汇编]`

Function **`0x0669DB22`** (calling metadata copier **`0x0669D67E`**) updates the active playback state whenever the user navigates between photos/videos:

| Parameter | RAM Address | Type | Encoding & Notes |
|---|---|---|---|
| **Master Playback Struct** | `0x08AA4480` `[反汇编]` | `struct` | `+0x14` (`u32`): playback error/no-image flag (`0`=valid); `+0x18` (`u32`): **DCF Folder Number** (`100..999`, `0xFFFF` if invalid); `+0x1C` (`u32`): **DCF File Number** (`1..9999`, `0xFFFF` if invalid); `+0x20` (`u32`): selected slot (`0/1/2`); `+0x24` (`u32`): **Active Drive** (`0`=`A:` Slot 1, `1`=`B:` Slot 2, getter **`0x0669E6B0`**); `+0x2C` (`u32`): active slot total file count. |
| **Current Image Index (1-based)** | `0x08CC2514` (`0x08CC0DA0 + 0x1774`) `[反汇编]` | `uint32_t` | Current displayed image index (`-1` if invalid/empty). Updated at `0x0669DC66`. |
| **Total Image Count (Active Slot)** | `0x08CC2518` (`0x08CC0DA0 + 0x1778`) `[反汇编]` | `uint32_t` | Total images in active slot (`-1` if invalid/empty). Updated at `0x0669DC5E` & `0x0669E6D0`. |
| **Per-Slot File Counts** | `0x08CD7DE0` (`uint32_t[2][3]`) `[反汇编]` | `struct[2]` | 12 bytes/slot (`slot 0` = Slot 1, `slot 1` = Slot 2): `[0]` total count, `[2]` current index. Updated at `0x0669DC7C..0x0669DC92` & `0x0669E6BC`. |
| **Current DCF Folder Number** | `0x08CC251C` (`0x08CC0DA0 + 0x177C`) `[反汇编]` | `uint16_t` | `100..999` (e.g., `100` for `100_PANA`; `0xFFFF` if none). Copied from `[0x08AA4480 + 0x18]` at `0x0669DC0C`. |
| **Current DCF File Number** | `0x08CC251E` (`0x08CC0DA0 + 0x177E`) `[反汇编]` | `uint16_t` | `1..9999` (e.g., `1` for `P1000001`; `0xFFFF` if none). Copied from `[0x08AA4480 + 0x1C]` at `0x0669DC10`. |
| **Active Drive Mirror** | `0x08CC252C` (`0x08CC2544 - 0x18`) `[反汇编]` | `uint32_t` | `0` = Slot 1 (`A:`), `1` = Slot 2 (`B:`). Copied from `[0x08AA4480 + 0x24]` at `0x0669DC18`. |
| **Playback Capture Date/Time & EXIF Cache** | `0x08CC2520` (12 B), `0x08CC266E` (12 B), `0x08CC207C` `[反汇编]` | `struct` | Populated by `0x0669D67E`: `0x08CC266E` holds capture timestamp (`u16 year, u8 month, u8 day...`, set to `9999/99/99` on error at `0x0669DBB6`); `0x08CC207C` holds playback HUD EXIF fields (Av, Tv, ISO, focal length, etc.). |
| **Current Media Type / Photo Style** | `0x08CC2168` (`0x08CC1DA0 + 0x3C8`, `u32`), `0x08CC2186` (`+0x3E6`, `u16`) `[反汇编]` | `uint32_t` / `uint16_t` | Media type (`0xB` = special/video) and recorded Photo Style ID of current playback file (`0x066AE752..0x066AE766`). |

---

### 3.3 `postboot3` DCF Database & Exact Full-Path Reconstruction (`A:\DCIM\...`) `[反汇编]`

In `postboot3`:
- **Active 56-byte Image Descriptor**: Stored at **`0x0B3D4224`** (`getter: 0x07864ACC(handle, dst_56b)`, `setter: 0x07864ADC(handle, src_56b)`).
- **DCF Directory Database**: Stored at **`0x0B5052C0`**, indexed by `(slot * 0x4650) + (dir_no - 100) * 20` (`0x0786B18A`).
- **Packed 32-bit DCF File Key (`*(uint32_t*)(desc + 4)`)** decoded at `0x07783F80..0x07783F96`:
  - `bits [27:24]` (`ubfx r3, r0, #24, #4`): File class (`3` = still/JPEG, `6` = video, `0xA` = RAW/RW2).
  - `bits [23:14]` (`ubfx r0, r0, #14, #10`): **`dir_no`** (`100..999`).
  - `bits [13:0]` (`ubfx r1, r1, #0, #14`): **`file_no`** (`1..9999`).
- **DCF Path Formatter (`0x07783FAE..0x0778404E`)** uses `eep_ow` naming config at **`0x062B5AA0`**:
  - `0x062B5AA0`: `"_PANA"` (5-char folder suffix) `[真机转储]`
  - `0x062B5AA6`: `"PANA"` (4-char file prefix; first char `'P'` used in standard mode) `[真机转储]`
  - `*(uint16_t*)0x062B5AB2`: `0` = standard Lumix naming (`"%c:%s\\%03d%5s\\%c%03d%04d%s"` -> `A:\DCIM\100_PANA\P1000001.JPG`), non-zero = custom 4-char prefix (`"%c:%s\\%03d%5s\\%4s%04d%s"` -> `A:\DCIM\100_PANA\PANA0001.JPG`).
  - Extensions at `0x07783EE0..0x07783F0C`: `.MP4`, `.MOV`, `.JPG`, `.RAW`, `.RW2`.

#### Ready-to-Use Luminol C Helper to Read Active Playback Path
```c
// Works directly from program.bin RAM without calling into postboot3!
int s5_get_playback_info(char *out_base_path, size_t max_len,
                         uint32_t *out_idx, uint32_t *out_total) {
    if (*(volatile uint16_t*)0x08A9288C != 0x3001) return 0; // Not in single playback
    if (*(volatile uint32_t*)0x08AA4494 != 0)      return 0; // Playback empty/error (+0x14)

    uint32_t drive   = *(volatile uint32_t*)0x08AA44A4;      // 0='A', 1='B'
    uint16_t dir_no  = *(volatile uint16_t*)0x08CC251C;      // 100..999
    uint16_t file_no = *(volatile uint16_t*)0x08CC251E;      // 1..9999
    if (dir_no == 0xFFFF || file_no == 0xFFFF) return 0;

    if (out_idx)   *out_idx   = *(volatile uint32_t*)0x08CC2514;
    if (out_total) *out_total = *(volatile uint32_t*)0x08CC2518;

    const char *dir_suf  = (const char*)0x062B5AA0;          // "_PANA"
    const char *file_pfx = (const char*)0x062B5AA6;          // "PANA"
    uint16_t custom_mode = *(volatile uint16_t*)0x062B5AB2;
    char drv_ch = (char)('A' + (drive & 1));

    if (custom_mode == 0) {
        snprintf(out_base_path, max_len, "%c:\\DCIM\\%03u%.5s\\%c%03u%04u",
                 drv_ch, dir_no, dir_suf, file_pfx[0], dir_no, file_no);
    } else {
        snprintf(out_base_path, max_len, "%c:\\DCIM\\%03u%.5s\\%.4s%04u",
                 drv_ch, dir_no, dir_suf, file_pfx, file_no);
    }
    return 1; // Append .JPG / .RW2 / .MOV / .MP4 as needed
}
```

---

## 4. GUI Screen-State Machine & Native OSD/Notification API

### 4.1 Three-Layer GUI State Architecture (`0x08A92874..0x08AA1120`) `[反汇编]`

The DC-S5 tracks its UI/display state across **three nested state variables** plus two display-output mode flags:

| Layer | RAM Address | Type | Accessor / Mutator | Role & Verified Values |
|---|---|---|---|---|
| **L1: Master Operating Mode** | `0x08AA1110` (`0x08AA10FC + 0x14`), override `0x08AA1120` (`+0x24`), sub-mode `0x08AA111C` (`+0x20`) `[反汇编]` | `uint32_t` | Getters: **`0x066BFDA0`** (returns `6` if `0x08AA1120!=0`, else `0x08AA1110`), `0x066BFDAE` (`+0x14`), `0x066BFDB4` (`+0x20`), `0x066BFDF8` (`+0x18`), `0x066BFDF2` (`+0x1C`) | Top-level camera mode: `1`=Rec/LiveView, `2`=Playback/Busy, `6`=Override/Transition/Special (`0x08AA1120!=0`, checked at `0x067FE5DE`). Sub-mode `0x08AA111C` values `2, 5, 10` map to playback class (`0x066BFDBA`). |
| **L2: Master GUI Mode Index** | `0x08A928B4` (`0x08A928B0 + 4`) `[反汇编]` | `uint32_t` | Setter: **`0x066BED42(uint32_t mode)`** (`0..0xFC`) | 253-state GUI controller (`0x06A1AFF4[253]`, 12 B/entry with enter/exit callback at `+0x08` invoked via `0x066BED2C(old,2)` then `0x066BED2C(new,1)`). E.g. `0xF4` = Main Menu (`0x068508EA`), `0x46` = Quick/Special Mode (`0x06897238`). |
| **L3: `OSDMD` Screen State ID** | **`0x08A9288C`** `[反汇编]` | `uint16_t` | Getter: **`0x066C1958`** *(Errata #1!)*; Setter: **`0x066C1982(uint16_t id)`** (396 callers!); Helpers: `0x066C195E` (`==0x1001`), `0x066C1970` (`==0x3001`), `0x066C19A0` (`0x3001` or `0x5004`), `0x066C19B8` (`0x3059..305C`, `0x112E`) | Granular 16-bit screen ID controlling HUD overlays, key routing, and touch hit-testing. See prefix taxonomy table below! |
| **`OSDDSPMODE` (HUD Overlay Level)** | `0x08A92874` `[反汇编]` | `uint8_t` | Setter: **`0x06820B2A(uint8_t)`** (`0..0x20`) | Cycles DISP info styles (Full HUD, Clean LiveView, Level Gauge, Control Panel, EVF/LCD OFF). |
| **`OSDPC` (OSD Page/Panel Code)** | `0x08A9288E` `[反汇编]` | `uint8_t` | Setter: **`0x06821042(uint8_t)`** (`0..6`) | Sub-panel overlay index (reset to `0` at `0x066BED84`). |
| **LV Display Pipeline Mode** | `0x08AA0CA7` (`0x08AA0C90 + 0x17`) `[反汇编]` | `uint8_t` | Read at `0x066AE6F6` | `0/1` = Live View / Recording pipeline; `2` = Playback / Auto Review pipeline. |
| **AVIO LCD/EVF Output State** | `0x08A9D664` `[反汇编]` | `struct` | Used in `0x0646DC50..0x0646EA40` (`avio_vfmt_lcdevf_change`) | Active display output routing / format descriptor (LCD vs EVF vs HDMI switch). |

#### `OSDMD` (`*(uint16_t*)0x08A9288C`) Screen State Prefix Taxonomy `[反汇编]`
Exhaustive scan of all **396 callers** of `gui_set_screen_state (0x066C1982)` reveals the complete hierarchical ID map:

| `OSDMD` Prefix / ID | Caller Count | Screen Family & Verified Specific IDs |
|---|---|---|
| `0x0000..0x020A` | 29 | **System / Boot / Power / Sleep / Low-level Dialogs**: `0x0000` (Blank/Off/Sleep, `0x06837D44`), `0x0001` (Init/Transition, 7 callers), `0x0002` (Power/Shutdown/Card Check), `0x0045..0x004D` (Lens/Card/System Alerts), `0x017E`, `0x01CA`, `0x020A`. |
| **`0x1001`** | 7 | **Main Live View (Idle / Shooting / Active Recording HUD)** — explicitly tested by **`gui_is_liveview (0x066C195E)`** and **`commit_ui (0x0683291C)`**! |
| `0x1013..0x112E` | 37 | **Live View Overlays / Q-Menu / Fn-Menu / AF-Area / MF Assist / Quick Sliders**: `0x102C..0x102E` (WB/ISO/Exposure quick sliders), `0x103B/0x103C/0x1042` (Fn/Q-Menu overlays), `0x10BE..0x10CB` (AF Point/MF Magnify), `0x10F1..0x10F3` (Recording/4K/6K/Time-lapse overlays), `0x112E` (tested in `0x066C19B8`). |
| `0x2001`, `0x2003` | 2 | **Auto Review / Quick Rec Review / Capture Preview** (`0x0689723E` calls `0x066BED42(0x46)` + `set_screen_state(0x2001)` + `commit_ui()`). |
| **`0x3001`** | 4 | **Main Single-Image Playback** — explicitly tested by **`gui_is_playback (0x066C1970)`** and softkey filter `0x0663F40A` (alongside `0x3005`, `0x3006`, `0x300A`). |
| `0x3002..0x30xx` | 79 | **Playback Sub-Screens**: `0x3002` (Multi-thumb / Calendar), `0x3005/3006/300A` (Playback Zoom / Video Play / Delete), `0x3059..0x305C` (RAW Dev / Retouch, tested in `0x066C19B8`). |
| `0x5004..0x502D` | 20 | **USB / PC Tether / HDMI / External I/O / Playback-Transfer Screens** (`0x5004` paired with `0x3001` in `0x066C19A0`). |
| `0x6009` | 2 | **Special Service / Firmware Update / Format Screen** (`0x0682344A`, `0x06823996`). |
| **`0x7000`** | 30 | **Main Setup / Camera Menu Top** (`0x068508F6` calls `0x066BED42(0xF4)` + `set_screen_state(0x7000)`). |
| `0x700C..0x70F2` | 57 | **Menu Sub-Pages, Wi-Fi/Bluetooth Pairing, & Modal Progress**: `0x7023/7057/7058/707B/707F/7082` (Menu sub-dialogs & Wi-Fi/BT setup), **`0x70B6`** (8 callers — Modal "Please Wait" / Processing screen, paired with `osdmsg_set(1)` at `0x0664DFA0`). |

---

### 4.2 Native `OSDMSG` / Toast / Banner / Dialog Engine & `commit_ui` `[反汇编]`

#### Data Structures
- **State Block (`0x08A92890`)**:
  - `+0x01`, `+0x06`, `+0x07` (`u8`): overlay display flags (setters `0x06814B92`, `0x06814B88`, `0x06814B9C` — each sets dirty byte `+0x05 = 1`).
  - `+0x05` (`u8`): `dirty` flag triggering OSD redraw.
  - `+0x08` (`u16`): `current_msg_id` (active persistent/timed message ID `1..0x271`, `0` = none).
  - `+0x0A` (`u16`): `pending_msg_id`.
  - `+0x18` (`uint64_t`): active key-block bitmask while message is visible (computed by `0x06814826`).
- **Active Status Array (`0x08AF70B8[0x272]`, 626 bytes)**:
  - `bit 0` (`0x01`): active; `bit 1` (`0x02`): one-shot toast; `bit 2` (`0x04`): auto-dismiss timer running.
- **Static Message Descriptor Table (`0x06A181E0[0x272]`, 16 bytes/entry)**:
  ```c
  typedef struct {
      uint16_t msg_id;         // +0x00: 0..0x271 (626 native localized messages!)
      uint16_t timer_id;       // +0x02: RTOS timer ID used by expire callback 0x06814AD8
      uint16_t duration_ms;    // +0x04: Default auto-dismiss ms (0=persistent, 1000/2000/3000/5000)
      uint8_t  flags;          // +0x06: Priority/display flags
      uint8_t  kind;           // +0x07: 2 = blocking modal dialog
      uint64_t key_block_mask; // +0x08: Buttons suppressed while shown
  } s5_osdmsg_desc_t;          // sizeof == 0x10 [反汇编]
  ```

#### Complete Native OSD / Toast API Table (`program.bin`) `[反汇编]`

| Function | Thumb Address | Signature | Behavior |
|---|---|---|---|
| `osdmsg_get_cur` | `0x06814798` | `uint16_t osdmsg_get_cur(void)` | Returns `*(uint16_t*)0x08A92898` (`0` if none active). |
| `osdmsg_set` | `0x068147B8` | `void osdmsg_set(uint16_t msg_id)` | Displays persistent native banner/dialog (`1..0x271`, e.g. `1`="Please wait"). |
| `osdmsg_clear` | `0x0681488E` | `void osdmsg_clear(uint16_t msg_id)` | Dismisses active native banner/dialog. |
| `osdmsg_one_shot` | `0x0681490A` | `void osdmsg_one_shot(uint16_t msg_id)` | Shows auto-dismissing toast for default `desc[msg_id].duration_ms`. |
| `osdmsg_one_shot_timed` | `0x068149DA` | `void osdmsg_one_shot_timed(uint16_t msg_id, uint16_t ms)` | Shows auto-dismissing toast with **custom duration in ms**! |
| `osdmsg_one_shot_beep` | `0x068149AA / 49BA / 49CA` | `void osdmsg_one_shot_beepX(uint16_t msg_id)` | Plays beep (`0x06811634(7/8/9)`) + shows one-shot toast. |
| `osdmsg_is_active` | `0x06814A2C` / `0x06814A52` | `int osdmsg_is_active(uint16_t msg_id)` | Returns `1` if `msg_id` is currently active in `0x08AF70B8`. |
| `osdmsg_timer_expire` | `0x06814AD8` | `void osdmsg_timer_expire(uint16_t timer_id)` | Clears expired toast bits (`bic #7`), updates key-block mask, sets dirty `+0x05=1`. |
| **`commit_ui`** | **`0x0683291C`** | `void commit_ui(void)` | Checks `0x066B27DE(0)` (busy/rec), `gui_is_liveview (0x066C195E)`, `*(u8*)0x08CC1C05` (`+0xE65`), and `*(u8*)0x08CC1C4C` (`+0xEAC`); either triggers immediate redraw via `0x06832906(0xFF)` or schedules deferred redraw by setting `*(uint8_t*)0x08AA116D = 1`. |

---

## 5. Touchscreen Hardware Driver & Raw `(x, y, pressed)` Pipeline

### 5.1 Real Hardware Bus, Controller IC & Interrupt Wiring `[反汇编]`

*(Corrects Errata #2, #3, #4 in [SOC_HARDWARE_AND_MMIO_MANUAL.md](SOC_HARDWARE_AND_MMIO_MANUAL.md)!)*

- **Bus**: **I2C2 (`0x7F058200`, INTID 284)**, 8-bit slave address **`0x48`** (7-bit **`0x24`**).
- **Controller IC Protocol**: **Cypress TrueTouch Gen4/Gen5/Gen6 PIP (Peripheral Interface Protocol)** — confirmed by 2-byte little-endian packet length header (`len / 10` = touch record count at `0x0681CDB2`), 10-byte finger records at offsets `+0x0A` (Finger 0) and `+0x14` (Finger 1), 5-bit touch ID `(hdr >> 8) & 0x1F` (`0x1F` = empty), and 2-bit event code `(hdr >> 13) & 3` (`1=DOWN, 2=MOVE, 3=UP`).
- **GPIO & Interrupt Pins**:
  - **Power Enable GPIO**: `0x7F081C34`
  - **Reset GPIO**: `0x7F08280C`
  - **Interrupt Pin GPIO**: `0x7F082810` (bit 4, active-low)
  - **External Interrupt Controller**: **EXTI4 (`0x7F085010`, INTID 404)** -> ISR **`0x0681D526`**.

*(By contrast, `I2C0 0x38` + `EXTI14` (`INTID 414`, `0x0671D4D4`) is the **NXP MMA8451Q/8452Q 3-axis accelerometer**, and `I2C0 0x70` (`0x067710F6`) is the **ROHM RPR-0521RS EVF eye proximity sensor**.)*

---

### 5.2 Complete Raw-to-GUI Pipeline (`0x0681CD16..0x0681D710` -> `0x067F3BBC`) `[反汇编]`

1. **IRQ & I2C2 Read (`0x0681D526` -> `0x0681CF2E`)**:
   - Driver state block at **`0x08AB1AE8`**: `+0x04` (`u8`) enabled, `+0x05` (`u8`) suppress, `+0x06` (`u8`) pinch_active, `+0x07` (`u8`) init_state, `+0x08` (`u16`) pinch_threshold, `+0x0A` (`u16`) last_pinch_dist, `+0x10/+0x11` (`u8`) prev_event0/1, `+0x24` (`u32`) last_timestamp.
   - Raw I2C2 RX buffer at **`0x090CD710`**; internal work ring at **`0x090CD570`**.
2. **Coordinate Scaling & 180° Flip Math (`0x0681D6FA`, `0x0681D702`)**:
   - Raw sensor panel coordinates: **`raw_x ∈ [0..959]`**, **`raw_y ∈ [0..639]`** (3:2 physical LCD panel).
   - Scaled to OSD/UI pixel coordinates (`640 × 480`):
     $$x = \lfloor (\text{raw\_x} \times 2) / 3 \rfloor \in [0..639], \qquad y = (\text{raw\_y} \times 3) \gg 2 \in [0..479]$$
   - Normalized 12-bit coordinates (`0..4095`):
     $$x_{\text{norm}} = (x \ll 12) / 640 \in [0..4095], \qquad y_{\text{norm}} = (y \ll 12) / 480 \in [0..4095]$$
   - If the articulating LCD is flipped 180° (`flip = 0x065450A6()` returns non-zero):
     $$x \leftarrow 639 - x, \quad y \leftarrow 479 - y, \quad x_{\text{norm}} \leftarrow 4095 - x_{\text{norm}}, \quad y_{\text{norm}} \leftarrow 4095 - y_{\text{norm}}$$
3. **2-Finger Pinch Gesture Detector (`0x0681D666`)**:
   - Computes fast Euclidean distance `d = (max(dx,dy) * 246 + min(dx,dy) * 102) >> 8`.
   - Emits `gesture = 5` (**PINCH_IN**) or `gesture = 6` (**PINCH_OUT**) when `|d - last_dist| >= pinch_threshold`.
4. **Live 22-Byte RAM Struct (`0x090CD4F4` and `0x08DBD28C`)**:
   ```c
   typedef struct __attribute__((packed)) {
       uint16_t x;       // +0x00: OSD X coordinate (0..639, 0x280)
       uint16_t y;       // +0x02: OSD Y coordinate (0..479, 0x1E0)
       uint16_t x_norm;  // +0x04: Normalized X (0..4095, 0xFFF)
       uint16_t y_norm;  // +0x06: Normalized Y (0..4095, 0xFFF)
       uint16_t state;   // +0x08: 0=NONE, 1=DOWN, 2=UP, 3=MOVE/HOLD
   } s5_touch_finger_t;  // sizeof == 10 (0x0A) [反汇编]

   typedef struct __attribute__((packed)) {
       s5_touch_finger_t f0;      // +0x00..+0x09: Primary finger
       s5_touch_finger_t f1;      // +0x0A..+0x13: Secondary finger
       uint16_t          gesture; // +0x14..+0x15: 0=NONE, 5=PINCH_IN, 6=PINCH_OUT
   } s5_touch_state_t;            // sizeof == 22 (0x16) @ 0x090CD4F4 & 0x08DBD28C [反汇编]
   ```
5. **Polling, GUI Queue Dispatch & Softkey Consumer**:
   - Main periodic poll loop at **`0x067F3BBC..0x067F3BE2`**:
     ```armasm
     0x067F3BBC: bl  0x065450A6        ; r0 = lcd_flip_flag()
     0x067F3BC0: mov r1, r0
     0x067F3BC2: ldr r0, =0x08DBD28C   ; s5_touch_state_t *out
     0x067F3BC4: bl  0x0681D5FC        ; touch_poll_read(out, flip) -> 1 if new event
     0x067F3BC8: cbz r0, 0x067F3BE6
     ; Posts msg_id = 0x0011F316 + 0xFA = 0x0011F410 (payload=0x08DBD28C, len=0x16)
     ; to GUI mailbox 0x115 via 0x067F0DDA!
     ```
   - Touch-driven virtual softkeys (18 primary entries at `0x06F0FD8C`, 8 secondary at `0x06F0FE1C`) are dispatched by **`0x0663F3F6`** via `0x066BDDC8(key_id, 0/1)`, checking `gui_get_screen_state (0x066C1958)` against playback states `0x3001/3005/3006/300A` for bit `0x40`.

---

### 5.3 Exact Luminol Plugin Read & Intercept Hook Points `[反汇编]`

| Use Case | Mechanism | Target Address | Notes |
|---|---|---|---|
| **Passive Live Read (Zero Hooks)** | Direct RAM read | **`0x090CD4F4`** or **`0x08DBD28C`** (`s5_touch_state_t`, 22 B) | Poll `f0.state != 0` (`1=DOWN`, `3=HOLD/MOVE`, `2=UP`) and read `f0.x` (`0..639`), `f0.y` (`0..479`), `f1`, and `gesture`. Already orientation-corrected for flipped LCD! |
| **Active Intercept / Consume / Suppress Touch** | Single 4-byte Thumb-2 `BL` patch | **`0x067F3BC4`** (`bl 0x0681D5FC`) | Hook `int my_touch_poll_read(s5_touch_state_t *out, int flip)`: call original `0x0681D5FC(out, flip)`; if your plugin overlay is open, consume `(out->f0.x, out->f0.y, out->f0.state)` and **return `0`** so `0x0011F410` is NEVER posted to Panasonic's GUI queue `0x115`! Cleanest possible touch-capture hook in the entire firmware. |
| **Driver-Level Touch Suppress Flag** | Write `1` byte | `*(uint8_t*)0x08AB1AED` (`0x08AB1AE8 + 5`) | Suppresses driver-level touch output without patching `.text`. |

---

## 6. Consolidated Errata & Cross-Audit Log

All five errata below were verified directly against `program.bin`, `postboot1.bin`, `postboot3.bin`, and `s5_program_ram.bin`:

1. **ERRATA-05-01 — `s5_fw_model_id_get (0x066C1958)` misidentified as Model ID** `[反汇编]`
   - **Affected Files**: `playground/Luminol/registry/s5_v29.json#L169`, `playground/Luminol/docs/reference/hardware-and-fw.md#L230`, [DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md](DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md#L247).
   - **Correction**: Rename to **`s5_gui_get_screen_state`** (`uint16_t`, reads `*(uint16_t*)0x08A9288C`, `OSDMD`). Use `0x067FF130` for actual model string/ID (`MC801`).
2. **ERRATA-05-02 — `I2C0 0x38` + `EXTI14` (`INTID 414`, `0x0671D4D4`) misidentified as Touchscreen** `[反汇编]`
   - **Affected File**: [SOC_HARDWARE_AND_MMIO_MANUAL.md](SOC_HARDWARE_AND_MMIO_MANUAL.md#L140) & [L435](SOC_HARDWARE_AND_MMIO_MANUAL.md#L435).
   - **Correction**: Reclassify as **NXP MMA8451Q/8452Q 3-Axis Accelerometer** (Electronic Level / Pitch & Roll, raw X/Y/Z stored at `0x08A9399C`).
3. **ERRATA-05-03 — `I2C0 0x70` (`0x067710F6`) misidentified as Battery Fuel Gauge / Touch IC** `[反汇编]`
   - **Affected File**: [SOC_HARDWARE_AND_MMIO_MANUAL.md](SOC_HARDWARE_AND_MMIO_MANUAL.md#L437).
   - **Correction**: Reclassify as **ROHM RPR-0521RS Optical Proximity / ALS Sensor (EVF Eye Sensor)** (`0x08AA6E11`).
4. **ERRATA-05-04 — Missing Real Touchscreen Hardware Entry (`I2C2 0x48` + `EXTI4`)** `[反汇编]`
   - **Affected File**: [SOC_HARDWARE_AND_MMIO_MANUAL.md](SOC_HARDWARE_AND_MMIO_MANUAL.md#L295) & [L441](SOC_HARDWARE_AND_MMIO_MANUAL.md#L441).
   - **Correction**: Document **I2C2 (`0x7F058200`, INTID 284) slave `0x48` (7-bit `0x24`, Cypress TrueTouch PIP)** + GPIOs `0x7F081C34` (PWR), `0x7F08280C` (RST), `0x7F082810` (IRQ) -> **EXTI4 (`0x7F085010`, INTID 404, ISR `0x0681D526`)**, live RAM struct `0x090CD4F4` / `0x08DBD28C`.
5. **ERRATA-05-05 — `s5_var_batt_mv10 (0x062A9200)` Unit Clarification** `[反汇编][真机转储]`
   - **Affected File**: `playground/Luminol/registry/s5_v29.json#L229`.
   - **Correction**: Clarify that `*(uint16_t*)0x062A9200` is the **raw 10-bit SAR ADC Bank 0 ch 11 reading (`0..1023`)** (live `788`), not pre-scaled mV/10; for exact percentage bar state use `*(uint16_t*)0x062A9216` / `0x06777DD8` (`100/75/50/20/5%` or `200`=AC) or `postboot5` `*(uint8_t*)0x0C11BE55` (`gWlvBattPer`).

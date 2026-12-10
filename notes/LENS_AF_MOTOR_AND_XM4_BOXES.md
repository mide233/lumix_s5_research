# Panasonic LUMIX DC-S5 (MC801 V2.90) — L-Mount Lens Subsystem, Actuator Control APIs, Autofocus (AF/DFD) Engine & CEVA-XM4 Subject Detection Manual

> **Scope & Verification Policy**: Wave-2 binary-verified reverse engineering of `03_program` (`0x06280000`), `postboot1` (`0x07267000`), `postboot3` (`0x07707000`), `postboot5` (`0x07F07000`), and `hm_c_ddr` / `hm_d_ddr` (`0x84268000` / `0x84568000`) for Panasonic LUMIX DC-S5 (`MC801`, Firmware V2.90).  
> **Evidence Tags**: Every address, struct field, register, and API is tagged with:
> - `[反汇编]` — Directly verified from ARM/Thumb-2 disassembly or `.rodata`/`.data` bytes of the decrypted V2.90 firmware binaries.
> - `[真机转储]` — Verified against on-device RAM dumps (`s5_program_ram.bin` / `s5_postboot_ram.bin`) or prior live-hardware logs.
> - `[推测]` — Inferred semantic name or interpretation where firmware contains no ASCII symbol string.

---

## Executive Summary & Critical Errata Alerts

Before diving into the subsystem maps, five concrete errata were discovered and binary-proven against existing `/work/notes/` documentation (see **§5** for full disassembly proofs):

1. **CRITICAL ERRATUM #1 (`0x7B193400` is NOT L-Mount!)**: Prior docs (`POSTBOOT_IMAGING_VIDEO_LENS.md` §4.1, `SOC_HARDWARE_AND_MMIO_MANUAL.md` §7.4) identified `0x7B193400` (`0x067091F2`, `0x06709580..0x0670B20C`, `0x08AB197C`, `0x090CD27C/3D6`) as the L-Mount serial bus. Disassembly proves **`0x7B193400` is the Sony IMX410 CMOS Image Sensor 4-wire serial register bus** (23 readout-mode tables at `0x06FC2F44`, chip-ID prefix `0x81`, 16-bit registers `0x0001..0x079F`, exposure lines `0x22..0x25`, LCG/HCG dual-gain `0x58`).
   - **TRUE L-Mount Lens Bus Controller**: **`0x7B040000` (`0x7B` Coprocessor #1)**, mailbox SRAM `0x7B044000`, doorbell MMIO `0x7C140750` / `0x7C140760`, GIC INTIDs `183 (0xB7)` & `185 (0xB9)`, lens-mount detect GPIO **`0x7F080C00 bit 4`**, wire magic **`"LDAFR"`** `[反汇编]`.
   - **TRUE IBIS Controller**: **`0x7B000000` (`0x7B` Coprocessor #0)** + **SPI2 `0x7F042000`**, mailbox SRAM `0x7B004000`, control context `0x08A9DB90` `[反汇编]`.
2. **ERRATUM #2 (`AF_CalPeakingSet` address)**: `0x06E3AB3C/3D` is a `.rodata` ASCII format string (`"vAF_CalPeakingSet(...)"`), NOT code. The actual Focus Peaking APIs are **`AVIO_PLANE_SetPeaking(output, thresh, color)` @ `0x0659833C`**, dual-output wrapper **`0x0659E9C8(thresh_lcd, thresh_hdmi, color)`**, and **`vAF_CalPeakingSet` @ `0x06598158`** `[反汇编]`.
3. **ERRATUM #3 (`hm_c_prog` load address)**: `DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` §4.2 listed `0x83E80000`. Disassembly of `0x067E07FE` proves `hm_c_prog` (`0x20000` B) loads to **`0x83E90000`** (`[0x067E0860] = 0x83E90000`) and `hm_d_prog` (`0x40000` B) loads to **`0x83EA0000`** `[反汇编]`.
4. **ERRATUM #4 (`0x06F4B4DC` lens ID table termination)**: Forward lookup `0x065B19F0(id)` terminates at entry `[13]` (`id == 0xFFFF`), whereas inverse lookup **`0x065B19D8(info)`** checks `info == 0xFFFF`, spanning **17 entries** `[0..16]` (`0x06F4B4DC..0x06F4B55C`) `[反汇编]`.
5. **ERRATUM #5 (`0x090C5D30 + 0x614` meaning)**: `+0x610` (`0..2`) and `+0x614` (`0..4`) are the **AF/MF Focus Control State Machine** (emitting assert/error codes `0x1215..0x121A` via `0x06666240`), NOT the physical lens-mounted flag. Physical mount detect is GPIO `0x7F080C00 bit 4` (`0x064AC6D4`), communication active is `*(u32*)(0x08AA9534 + 0x24)`, and high-level mount/comm state is `*(u32*)(0x090C5D30 + 0x4D4)` (`0..0x10`) `[反汇编]`.

---

## §1. Complete `0x090C5D30` Master Lens Struct & Companion Lens Tables

### 1.1 Architectural Overview of the Lens Data Hierarchy

The DC-S5 lens subsystem does not store everything in a single flat structure. Instead, four tightly synchronized structures in `program.bss` divide raw L-Mount protocol data, parsed descriptors, high-level camera state, and EXIF/OSD snapshots `[反汇编]`:

```
  [L-Mount Bus 0x7B040000 / "LDAFR" Frames]
                    │
                    ▼
   0x08E21B80 (Raw L-Mount Control / Actuator & Adapter State)
   0x08E21ED8 (Pointer Table to Parsed Lens Static ROM & Cyclic RX Blocks)
                    │  synced by 0x06658152..0x06658888, 0x066548BC, 0x0662449A
                    ▼
   0x090C5D30 (Master Lens & Optical State Struct — 427 literal refs, 503 offsets)
                    │  copied by 0x06512700..0x06512A2C & 0x06751554..0x06751CE6
                    ├──► 0x090C9408 (Synced Camera/Lens Mirror for EXIF 0x067A2EE2 & XM4)
                    └──► 0x08B46AF0 (Live Telemetry / OSD Block; +0x64 = 0x08B46B54 Focus Dist mm)
```

### 1.2 `0x090C5D30` Offset-by-Offset Master Field Map

Exhaustive static scanning of all **427 exact literal-pool references** to `0x090C5D30` (plus 62 direct sub-address literal references such as `0x090C607C`, `0x090C6288`, `0x090C6370`, `0x090C6748`, `0x090C68C4`, `0x090C694C`) across `03_program` yields **503 unique offsets**. Below are all binary-verified functional fields:

| Offset | Abs Address | Type | Tag | Field / Semantics | Verified Accessors / Evidence |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `+0x014` | `0x090C5D44` | `u8` | `[反汇编]` | Lens optical state byte copied into XM4/tracking context (`+0x10`) | Read at `0x067030FE` |
| `+0x020` | `0x090C5D50` | `u8` | `[反汇编]` | Lens mount/optical status flag copied to EXIF `+0xA80` & telemetry `0x08B46AF0 + 1` | Read at `0x067A36CA`, `0x06751554` |
| `+0x0E4..+0x15F` | `0x090C5E14` | `u8[0x7C]` | `[反汇编]` | 124-byte optical calibration / shading parameter block | Copied by `0x06716874` & `0x06751C7A` |
| `+0x16A` | `0x090C5E9A` | `u16` | `[反汇编]` | Focal/zoom step index 1 (copied to EXIF `+0xA6E`) | Read at `0x067A36xx` |
| `+0x174` | `0x090C5EA4` | `u16` | `[反汇编]` | Focal/zoom step index 2 (copied to EXIF `+0xA78`) | Read at `0x067A36xx` |
| `+0x17A` | `0x090C5EAA` | `u16` | `[反汇编]` | Auxiliary zoom/optical index `[推测]` | Read alongside `+0x174` |
| `+0x34A` | `0x090C607A` | `u16` | `[反汇编]` | **Effective Aperture / F-number Av** (paired with `+0x994` when `+0x9A4 != 0`) | Read at `0x067A2FB8` & `0x067A4A6E` (EXIF) |
| `+0x34C` | `0x090C607C` | `void*` | `[反汇编]` | Pointer to `0x40`-byte lens optical header block | Read at `0x0678141A` |
| `+0x350` | `0x090C6080` | `void*` | `[反汇编]` | Pointer to `0x298`-byte lens distortion/shading correction table | Read at `0x065C8B4C` |
| `+0x364` | `0x090C6094` | `u32` | `[反汇编]` | AF/Lens optical validity/mode word (copied to XM4 ctx `+0x14`; checked in AF assist `0x0659E8DC`) | Read at `0x06703102`, `0x0659E8DC` |
| `+0x368` | `0x090C6098` | `u16` | `[反汇编]` | **Min Aperture (smallest opening / max F-number Av, raw)** | Written at `0x06658526..0x06658606`, read at `0x066C2EFA` |
| `+0x36A` | `0x090C609A` | `u16` | `[反汇编]` | **Min Aperture (effective Av, clamped)** | Written at `0x06658526..0x06658606` |
| `+0x36C`, `+0x36D` | `0x090C609C` | `u8`, `u8` | `[反汇编]` | Lens telemetry/EXIF capability flags | Read at `0x0675159E/A4`, `0x067A49A0` |
| `+0x39C` | `0x090C60CC` | `u32` | `[反汇编]` | **Focus Home / Parked Motor Target Position** (passed as `target` to `0x0666144A(dir=2, ...)` in `0x065933A8`) | Read at `0x065933BA` |
| `+0x400`, `+0x401` | `0x090C6130` | `u8`, `u8` | `[反汇编]` | Lens active communication / power status flags | `0x06658740..0x0665887A`, `0x06751C0C` |
| `+0x488`, `+0x48C` | `0x090C61B8` | `void*`, `void*` | `[反汇编]` | Parsed lens capability sub-struct pointers | Written/read at `0x06658220`, `0x066582FA`, `0x066583DE` |
| `+0x4BC` | `0x090C61EC` | `u16` | `[反汇编]` | **Current Focal Length (adapted / secondary lens path, mm)** | Returned by `0x0665457C` when `[0x08E21B80+0xE4]==1` |
| `+0x4C0` | `0x090C61F0` | `u16` | `[反汇编]` | **Current Focal Length (mirrored from `+0x4F4` for EXIF `+0xA7C`)** | Copied at `0x0665839C` |
| `+0x4C5` | `0x090C61F5` | `u8` | `[反汇编]` | Focus drive direction/check flag (`==1` triggers `+0xAE8` sentinel check `-0x8000`) | Read at `0x0659F8E0` |
| `+0x4C8` | `0x090C61F8` | `s16/u16` | `[反汇编]` | **Current / Target Aperture Av** (1/256 EV units) | `0x06658562`, `0x066585B2`, `0x06658612` |
| `+0x4D4` | `0x090C6204` | `u32` | `[反汇编]` | **Lens Mount / Comm State Machine** (`0..0x10`) | Switched at `0x06658286`, set via `0x06658152 → 0x06658888` |
| `+0x4E0` | `0x090C6210` | `u32` | `[反汇编]` | **Leica M-Adapter 6-Bit Lens Code / Table Index** | Populated by `0x06545EB4` / `0x06545F58` |
| `+0x4E4` | `0x090C6214` | `const void*` | `[反汇编]` | **Pointer to Active Entry in Leica M-Adapter DB (`0x06FABDAC`)** (entry `+0x06` = focal length, `+0x0E` = min_fl×10, `+0x10` = max_fl×10, `+0x16` = 60B ASCII name) | Read by `0x06654572` (focal length fallback) & `0x06545EB4` |
| `+0x4EE` | `0x090C621E` | `u16` | `[反汇编]` | **Manual / Adapter Focal Length (mm)** | Returned by `0x06654542/50` & `0x066569C2` |
| `+0x4F4` | `0x090C6224` | `u16` | `[反汇编]` | **Active Focal Length (source for `+0x4C0`)** | Read at `0x0665839C` |
| `+0x4FA` | `0x090C622A` | `u8` | `[反汇编]` | **Lens Firmware Version Byte 0 (Major)** (copied from `[*(u32*)(0x08E21ED8+4) + 0]`) | Written at `0x066548C6`, read with `rev16` by `0x0665489C` |
| `+0x4FB` | `0x090C622B` | `u8` | `[反汇编]` | **Lens Firmware Version Byte 1 (Minor)** (copied from `[*(u32*)(0x08E21ED8+4) + 1]`) | Written at `0x066548CE`, mirrored to `*(u16*)0x062B266C` (`0x066548D8`) |
| `+0x558..+0x567` | `0x090C6288` | `struct` | `[反汇编]` | Lens calibration/reset sub-block (`+0x558 u8`, `+0x55C/+0x560/+0x564 u32`) | Cleared at `0x06654886..92`, base returned by `0x06654898` |
| `+0x58A` | `0x090C62BA` | `u16` | `[反汇编]` | **Focus Motor Far / Infinity Limit Position** (adapted lens fallback) | Returned by `0x0665AF98` (`0x0665AFA8`) |
| `+0x58C` | `0x090C62BC` | `u16` | `[反汇编]` | **Focus Motor Near Limit Position** (adapted lens fallback) | Returned by `0x0665B02E` (`0x0665B03E`) |
| `+0x5B0` | `0x090C62E0` | `u32` | `[反汇编]` | Optical state word copied to XM4 context `+0x0C` | Read at `0x067030F6` |
| `+0x5BC`, `+0x5DC` | `0x090C62EC` | `u16`, `u8` | `[反汇编]` | Lens state copied into XM4 context `+0x26`, `+0x24` | Read at `0x06703120`, `0x0670312A` |
| `+0x5D0` | `0x090C6300` | `void*` | `[反汇编]` | Optical metadata struct pointer (copied to EXIF `+0x9CC`) | Read at `0x067A3D1A` |
| `+0x610` | `0x090C6340` | `u32` | `[反汇编]` | **Focus Control Sub-State (`0`, `1`, `2`)** (paired with `+0x614`; error `0x1215` if `+0x614==3 && +0x610==1`) | `0x06707B3A..0x06707BA6` |
| `+0x614` | `0x090C6344` | `u32` | `[反汇编]` | **AF/MF Focus Control State Machine (`0..4`)** *(see Erratum #5!)* | `0x06707B98`, `0x06707FA0..0x067080A8`, `0x066128D6..0x06612D86` |
| `+0x618` | `0x090C6348` | `u32` | `[反汇编]` | Focus mode/state companion word | `0x06751C18..28` |
| `+0x62C` | `0x090C635C` | `u8` | `[反汇编]` | AF/focus assist sub-mode flag (`==1` selects `0x06305D34` tuning entry) | Read at `0x06597FBC` |
| `+0x632..+0x63F` | `0x090C6362` | `struct` | `[反汇编]` | Live Focus/Zoom Telemetry flags (`+0x637` enables 708B copy to `0x090CA0C8`; `+0x63C` = active focus/AF mode `4/5/6` checked in `0x064A1408`, `0x064A1460`, `0x0659E8CE`) | `0x06751538`, `0x06751BE4..C40`, `0x0659E8CE` |
| `+0x640..+0x69F` | `0x090C6370` | `u8[0x60]` | `[反汇编]` | 96-byte focus/lens telemetry block (copied verbatim to `0x08B46AF0 + 0x70`) | Copied at `0x06751C60` |
| **`+0x6A0`** | **`0x090C63D0`** | **`s32/u32`** | `[反汇编]` | **Current Focus Distance (mm)** — written by `0x0662449A` from `0x066544FE()`, copied to **`0x08B46B54` (`0x08B46AF0 + 0x64`)** by `0x067519DE` when `0x067081A6() == 1` | `0x0662449A`, `0x067519DE`, `0x066544FE` |
| `+0x6A4` | `0x090C63D4` | `u16` | `[反汇编]` | Focus/AF status bitfield (bit 0 set on AF completion at `0x06597E42/7A`) | `0x06597E3E..7E` |
| `+0x6AC` | `0x090C63DC` | `u8` | `[反汇编]` | AF/lens assist enable bitfield (bit 0 checked at `0x0659E8E4`) | `0x0659E8E4` |
| `+0x6B0..+0x973` | `0x090C63E0` | `u8[0x2C4]` | `[反汇编]` | 708-byte lens optical/DFD profile block (copied to `0x090CA0C8` when `+0x637 != 0`) | `0x06512A00`, `0x06708506` |
| `+0x994` | `0x090C66C4` | `u16` | `[反汇编]` | **Wide-Open Aperture (F_open Av, raw 1/256 EV)** | `0x0665854A..0x066585F0`, `0x06751B80`, `0x067A2FB8` |
| `+0x996` | `0x090C66C6` | `s16` | `[反汇编]` | **Wide-Open Aperture (F_open Av, effective — converted via `0x0670FA5A` for DOF/step calc)** | `0x0665854A..0x066585F0`, `0x0665AE12`, `0x0665AE44` |
| `+0x998..+0x99D` | `0x090C66C8` | `u16/u8` | `[反汇编]` | Aperture step/range parameters (`+0x998 u16`, `+0x99A u8`, `+0x99B u8`, `+0x99C u16`) | `0x066585xx` |
| `+0x9A4` | `0x090C66D4` | `u8` | `[反汇编]` | **Aperture Valid / Electronic Aperture Available Flag** (`!= 0` enables EXIF F-number & aperture control) | `0x067A2FB0`, `0x067A4A66`, `0x066C2C7C`, `0x0659F908` |
| `+0x9CC` | `0x090C66FC` | `u8` | `[反汇编]` | Focus drive request/completion bitfield (bit 0 set by `0x065933CA`) | `0x065933CA..D8` |
| `+0x9CD` | `0x090C66FD` | `u8` | `[反汇编]` | Lens flag copied to XM4 context `+0x29` | `0x0670313A` |
| **`+0x9D0`** | **`0x090C6700`** | **`u16`** | `[反汇编]` | **EXIF Focal Length (mm)** — multiplied by `10` at `0x067A4AA0` (`0x067A4A9C` & `0x067A3026`) for EXIF `FocalLength` rational (`val*10 / 10`) | `0x067A3026`, `0x067A4A9C..A0` |
| **`+0xA18`** | **`0x090C6748`** | **`u32`** | `[反汇编]` | **Lens Vendor / Protocol Info Code** — populated by `0x067412CE → 0x065B19F0(id)` from table `0x06F4B4DC` (see §1.4) | `0x067412CE`, `0x066584E8` |
| `+0xA9C` | `0x090C67CC` | `u8` | `[反汇编]` | **`is_panasonic_lens` Flag** (`1` when `[0x08E21B80 + 0x48] == 0x0101`) | `0x066582B8..F6` |
| `+0xA9D` | `0x090C67CD` | `u8` | `[反汇编]` | **`is_leica_lens` Flag** (`1` when `[0x08E21B80 + 0x48] == 0x0100`) | `0x066582B8..F6` |
| **`+0xAA0`** | **`0x090C67D0`** | **`u8`** | `[反汇编]` | **Lens OIS Capability Flag** — `0x06660260()` returns `2` if non-zero (Dual-IS2/OIS lens), `0` otherwise (checked in MakerNote `0x067A3806`) | Written at `0x06658378`, read by `0x06660260` |
| `+0xAA3..+0xAA7` | `0x090C67D3` | `u8[5]` | `[反汇编]` | OIS / Dual-IS / Lens capability bitflags | `0x06658358..96` |
| `+0xAD1` | `0x090C6801` | `u8` | `[反汇编]` | Lens command bypass/busy guard flag | Checked at `0x0664E9F2` |
| `+0xADE` | `0x090C680E` | `u16` | `[反汇编]` | Focus drive speed/step parameter | `0x0659290A`, `0x06592984` |
| `+0xAE0`, `+0xAE4` | `0x090C6810` | `u32`, `u32` | `[反汇编]` | Focus drive state/command words (`0x0C` written at `0x065A28E0`) | `0x065A28A6..E0` |
| `+0xAE8` | `0x090C6818` | `s16` | `[反汇编]` | Focus step / infinity sentinel (`-0x8000` checked at `0x0659F8EE..F6`) | `0x0659F8EE` |

---

### 1.3 Companion Lens Structs: `0x08E21B80`, `0x08E21ED8` & Focus/Ring/Encoder Getters

#### A. `0x08E21B80` — Raw L-Mount Control, Actuator Staging & Adapter State `[反汇编]`

| Offset | Abs Addr | Type | Field / Purpose | Verified Accessors |
| :--- | :--- | :--- | :--- | :--- |
| `+0x08` | `0x08E21B88` | `u32` (`u16` in `0x3A`) | **Staged Target Absolute Focus Position** | Read by `0x06593288` (abs move), `0x065932B2` (`0x3A` move) |
| `+0x0C` | `0x08E21B8C` | `s16` | **Staged Relative Focus Steps** (`<0` → `dir=3`, `>=0` → `dir=4`) | Read by `0x065932EA` (`0x065932E4`), `0x06593372` (`0x0659336C`) |
| `+0x12` | `0x08E21B92` | `u8` | Staged Focus Mode/Flag for opcode `0x3A` | Read by `0x065932B0` |
| `+0x16` | `0x08E21B96` | `u16` | **Staged Target Aperture Av** (1/256 EV) | Read by `0x065932D4` (`0x065932C8`) |
| `+0x18` | `0x08E21B98` | `s16` | **Staged Aperture Delta Av** | Read by `0x065932D0` |
| `+0x1A` | `0x08E21B9A` | `u8` | **Staged Aperture Drive Mode** | Read by `0x065932CE` |
| `+0x1C` | `0x08E21B9C` | `u16` | **Staged Aperture Param / Speed** | Read by `0x065932CC` |
| `+0x48` | `0x08E21BC8` | `u32` | **L-Mount Vendor ID**: `0x0100` = Leica, `0x0101` = Panasonic | Checked at `0x066582B8`, `0x0665B752`, `0x065933EC` |
| `+0x5E` | `0x08E21BDE` | `u16` | Focus/aperture status word | Returned by `0x0665B728` |
| `+0x8C` | `0x08E21C0C` | `u8` | **Panasonic Special Ring / Switch Bit 0** (`& 1`) | Returned by `0x0665A416` (called by `0x0665B760` for Panasonic lenses) |
| `+0xB4` | `0x08E21C34` | `u32` | Physical mount/adapter type | `0x06658xxx` |
| `+0xE0` | `0x08E21C60` | `u32` | Native L-Mount lens descriptor ready flag | Checked at `0x06654606`, `0x0665485C`, `0x0665A3D6` |
| `+0xE4` | `0x08E21C64` | `u32` | Adapted focal-length override flag (`==1` → `0x090C5D30 + 0x4BC`) | Checked at `0x06654564`, `0x066545AA` |
| `+0xE8` | `0x08E21C68` | `u32` | Lens comm active/init guard | Checked at `0x0664E9F8`, set to `0xFF` at `0x0664EB0A` |
| `+0xFB` | `0x08E21C7B` | `u8` | Bypass command queue throttle flag | Checked at `0x0664E9E0` |
| `+0x134` | `0x08E21CB4` | `u32` | Active L-Mount transaction/packet state (`==5` bypasses queue) | Checked at `0x0664E9D8` |
| `+0x13C` | `0x08E21CBC` | `u16` | **Staged Focus Drive Speed** (for absolute move `0x06593280`) | Read at `0x0659328A` |
| `+0x150` | `0x08E21CD0` | `u32` | Last command timestamp (`0x066C19E2()`) | Written at `0x0664EA4C` |
| `+0x1A0` | `0x08E21D20` | `u32` | Adapter Mode (`1` = Leica M, `2` = Leica R, `3/4` = native L) | `0x06545xxx` |
| **`+0x1B5`** | **`0x08E21D35`** | **`char[96]`** | **Adapter/Sigma MC-21 ASCII Lens Model Name** (matched against EF/MC-21 DB at `0x06F4D748`) | `0x0658B4EA` |

#### B. `0x08E21ED8` — Pointer Table to Parsed L-Mount Lens ROM & Live Cyclic Blocks `[反汇编]`

| Pointer Slot | Target Struct Key Offsets | Verified Consumers |
| :--- | :--- | :--- |
| `[+0x04]` | **Live Cyclic RX Status Block**: `+0x00 u8` Lens FW Major, `+0x01 u8` Lens FW Minor, `+0x0A u16` Open Av, `+0x0C u16` Min Av, **`+0x0E u16` Current Zoom Encoder / Focal Length**, **`+0x10 s32` Current Focus Distance (mm)**, `+0x26 u8` Focus Limit Switch active bit | `0x06654508`, `0x06654588`, `0x066548C2`, `0x0665AFCE`, `0x0665B6E8`, `0x0665A3EA` |
| `[+0x08]` | **Static Lens ROM Descriptor**: **`+0x07 char[60]` ASCII Lens Model Name** (native L-Mount!), `+0x44 u16` Cap Mask 0, `+0x46 u16` Cap Mask 1 (`bit 9` = distance/LUT cap at `0x066545DC`, `bit 8` = focus limiter cap at `0x0665A3FA`), **`+0x48 u16` Min Focal Length (wide)** (`0x0665B6EE`, `0x06654532`), **`+0x4A u16` Max Focal Length (tele)** (`0x0665B706`), **`+0x52 u16` / `+0x110 u32` Prime Focus Far/Inf Limit**, **`+0x7C u16` / `+0x114 u32` Prime Focus Speed/Limit** | `0x06654530`, `0x066545D6`, `0x0665AFEC/F2`, `0x0665B022/28`, `0x0665B6EA`, `0x0665B702` |
| `[+0x0C]` | **Focus/Zoom Limits Block**: `+0x00 u8 bit 4` = Zoom-indexed focus LUT present (`0x0665AFC8`), **`+0x7C u16` Focus Limiter Near Stop**, **`+0x7E u16` Focus Limiter Far Stop** | `0x0665AFC6`, `0x0665A3FE..0C` |
| `[+0x34]` | **Zoom-Indexed Focus Curve LUT**: `+0x00 u8` entry count, `+0x02` zoom knots, `+0x2C` Near Limit table (`0x0665B05A`), `+0x7C` Far/Inf Limit table (`0x0665AFD6`), `+0xCC` Drive Speed/Limit table (`0x0665B00C`) | `0x0665AFD0..0x0665B064` (interpolated via `0x0665AEE8`) |
| `[+0x48]` | **Live Lens Rings / Switches / MF Clutch Block**: **`+0x00 u8` Ring & Switch Bitmask**: `bit 0` = AF/MF switch / MF clutch (`0x0665B7AC`), `bit 1` = Focus Ring touched/moving (`0x0665B770`), `bit 2` = Zoom Ring / switch (`0x0665B730`; Panasonic uses `0x08E21B80+0x8C bit 0`), `bit 3` = Focus button/limit (`0x0665B7D8`); **`+0x02 u16` Aperture Ring raw milli-EV** (converted to 1/256 EV via `0x0665B71E → 0x06661048`) | `0x0665B71E..0x0665B802`, `0x0665A422..76`, AF engine `0x064A1384..146C` |
| `[+0x50]` | **Secondary / Fallback Active Optical Block**: `+0x10 u16` Focal Length (`0x06654590`), `+0x14 s32` Focus Distance mm (`0x06654522`) | `0x06654520`, `0x0665458E` |
| `[+0x58]` | OIS / Dual-IS capability descriptor | `0x066583xx` |
| `[+0x74]` | Vendor / Lens ID identification block | `0x066584xx` |
| `[+0xA0]` | 3D Optical LUT (focal × distance × aperture) interpolated by `0x06654626` | `0x06654630..0x06654836` |

#### C. Key Verified Optical Telemetry Getters (`03_program`) `[反汇编]`

| Function | Prototype / Return Value | Logic Summary |
| :--- | :--- | :--- |
| **`0x066544FE`** | `int32_t get_focus_distance_mm(void)` | If `[0x08AA9534+0x24] != 0`: returns `[*(0x08E21ED8+4) + 0x10]` clamped `>= 0`; else if `0x0659288C()`: `[0x08E22050 + 0x1C]`; else `[*(0x08E21ED8+0x50) + 0x14]`. Written to `0x090C5D30+0x6A0` by `0x0662449A`, mirrored to **`0x08B46B54`** by `0x067519DE`. |
| **`0x06654526`** | `uint16_t get_focal_length_mm(void)` | Priority: (1) Native L-Mount `[*(0x08E21ED8+8)+0x48]`, (2) Manual/Adapter `0x090C5D30+0x4EE`, (3) Adapted override `0x090C5D30+0x4BC`, (4) Live cyclic zoom `[*(0x08E21ED8+4)+0x0E]` / `[*(0x08E21ED8+0x50)+0x10]`, (5) Leica M-Adapter table `[*(0x090C5D30+0x4E4)+0x06]`. |
| **`0x0665489C`** | `uint16_t get_lens_fw_version(void)` | Reads `0x090C5D30+0x4FA` (`u16`) byte-swapped (`rev16`), populated from `[*(0x08E21ED8+4)+0..1]` by `0x066548BC`. |
| **`0x0665AF98`** | `uint32_t get_focus_far_limit_pos(void)` | Returns infinity/far motor position (zoom-interpolated from `[0x08E21ED8+0x34]+0x7C`, prime `[+8]+0x52/+0x110`, or adapted `0x090C5D30+0x58A`). |
| **`0x0665B02E`** | `uint32_t get_focus_near_limit_pos(void)` | Returns near/macro motor position (zoom-interpolated from `[0x08E21ED8+0x34]+0x2C`, prime `[+8]`, or adapted `0x090C5D30+0x58C`). |
| **`0x0665AFF8`** | `uint32_t get_focus_drive_speed_limit(void)` | Returns zoom-interpolated focus speed/step limit from `[0x08E21ED8+0x34]+0xCC` or prime `[+8]+0x7C/+0x114`. |
| **`0x0665B6E6`** / **`0x0665B6FE`** | `int is_at_wide_end(void)` / `int is_at_tele_end(void)` | Compares live zoom `[*(0x08E21ED8+4)+0x0E]` against `[*(0x08E21ED8+8)+0x48]` (min FL) and `+0x4A` (max FL). |
| **`0x0665B7AC`** / **`770`** / **`730`** / **`7D8`** | `int get_lens_ring_switch_bit(void)` | Reads `[*(0x08E21ED8+0x48)+0]` bits `0` (AF/MF clutch), `1` (focus ring), `2` (zoom ring), `3` (lens button/limiter). |
| **`0x0665B71E`** | `int get_aperture_ring_av(void)` | Converts `[*(0x08E21ED8+0x48)+2]` (milli-EV) to 1/256 EV via `0x06661048`. |
| **`0x06660260`** | `int get_lens_ois_cap(void)` | Returns `2` if `*(u8*)(0x090C5D30 + 0xAA0) != 0`, else `0`. |

---

### 1.4 Complete Dump of Lens Vendor/Protocol ID Lookup Table `0x06F4B4DC` `[反汇编]`

Accessed by two functions:
- **Inverse lookup (`info → id`)**: `0x065B19D8(uint32_t info)` scans `*(u32*)(entry+0)` until `0x0000FFFF` (all 17 entries), returning `*(u16*)(entry+4)`.
- **Forward lookup (`id → info`)**: `0x065B19F0(uint16_t id)` scans `*(u16*)(entry+4)` until `0xFFFF` (stops at entry `[13]`, returning `info=0x0100` as default fallback for unknown IDs; called by `0x067412CE` to populate `0x090C5D30 + 0xA18`).

| Index | ROM Address | `w0` (`info` -> `+0xA18`) | `w1` (`id` / protocol code) | Notes `[反汇编]` / `[推测]` |
| :---: | :--- | :--- | :--- | :--- |
| 0 | `0x06F4B4DC` | `0x00000000` | `0x00000000` | Unmounted / None `[推测]` |
| 1 | `0x06F4B4E4` | `0x00000001` | `0x00000001` | Protocol/Vendor Class 1 |
| 2 | `0x06F4B4EC` | `0x00000002` | `0x00000002` | Protocol/Vendor Class 2 |
| 3 | `0x06F4B4F4` | `0x00000003` | `0x00000003` | Protocol/Vendor Class 3 |
| 4 | `0x06F4B4FC` | `0x00000005` | `0x00000005` | Protocol/Vendor Class 5 |
| 5 | `0x06F4B504` | `0x00000006` | `0x00000006` | Protocol/Vendor Class 6 |
| 6 | `0x06F4B50C` | `0x00000007` | `0x00000007` | Protocol/Vendor Class 7 |
| 7 | `0x06F4B514` | `0x00000008` | `0x00000008` | Protocol/Vendor Class 8 |
| 8 | `0x06F4B51C` | `0x00000009` | `0x00000009` | Protocol/Vendor Class 9 |
| 9 | `0x06F4B524` | `0x0000000B` | `0x0000000B` | Protocol/Vendor Class 11 |
| 10 | `0x06F4B52C` | `0x0000000C` | `0x0000FFF2` | Extended / Adapter ID `0xFFF2` |
| 11 | `0x06F4B534` | `0x0000000D` | `0x0000FFF3` | Extended / Adapter ID `0xFFF3` |
| 12 | `0x06F4B53C` | `0x0000000E` | `0x0000FFF4` | Extended / Adapter ID `0xFFF4` |
| 13 | `0x06F4B544` | `0x00000100` | `0x0000FFFF` | **Leica L-Mount (`0x0100`)** — also forward-lookup sentinel! |
| 14 | `0x06F4B54C` | `0x00000101` | `0x0000FFFF` | **Panasonic L-Mount (`0x0101`)** (reachable via inverse `0x065B19D8`) |
| 15 | `0x06F4B554` | `0x00000102` | `0x0000FFFF` | **Sigma / Alliance L-Mount (`0x0102`)** `[推测]` (reachable via `0x065B19D8`) |
| 16 | `0x06F4B55C` | `0x0000FFFF` | `0x0000FFFF` | **End-of-table terminator** (`w0 == 0xFFFF`) |

*Related Lens Identification Databases in `.rodata`* `[反汇编]`:
- **`0x06FABDAC`**: Leica M-Adapter 6-bit coded lens database (84 bytes/entry: `+0x00` idx, `+0x04` 6-bit code, `+0x06` nominal focal length, `+0x0E` min_fl×10, `+0x10` max_fl×10, `+0x16` 60-byte ASCII name e.g. `"Summilux-M 1:1.4/35 ASPH."`). Active entry pointer stored at `0x090C5D30 + 0x4E4`.
- **`0x06F4D748`**: Canon EF / Sigma MC-21 adapted lens string table matched against `0x08E21D35` (`0x08E21B80 + 0x1B5`).

---

## §2. L-Mount Serial Protocol (`0x7B040000`) & Direct Motor / Aperture / IBIS APIs

### 2.1 Bus Separation Proof: `0x7B193400` (IMX410 Sensor) vs `0x7B040000` (L-Mount) vs `0x7B000000` (IBIS) `[反汇编]`

| Hardware Base | Coprocessor / Peripheral | Proof in `03_program` Disassembly |
| :--- | :--- | :--- |
| **`0x7B193400`** | **Sony IMX410 CMOS Sensor 4-Wire Serial Bus** *(NOT L-Mount!)* | `0x067091F2` (`0x0670945E`, `0x0670951E`, `0x0670B1B0`) writes 23 readout modes from table **`0x06FC2F44`** (157/115 entries of 16-bit regs `0x0001..0x079F`) with Sony `0x81` chip-ID prefix; `0x06709580..0x0670B20C` updates sensor exposure lines (`0x0022..0x0025`) and LCG/HCG dual-native gain (`0x0058` = `0x1000/0x2000/0x6000`). `0x7F080814` is sensor XCLR reset; `0x7B196000/6990` is sensor TG/VSync. `0x08AB197C`, `0x090CD27C`, `0x090CD3D6` are sensor register shadow/state structs. |
| **`0x7B040000`** | **TRUE L-Mount Lens Bus (`0x7B` Coprocessor #1)** | Init `0x064AB520` (called by `0x06658C2C`), ISR `0x06497234 → 0x064AB5CE` on GIC INTIDs **`183 (0xB7)` & `185 (0xB9)`**, mailbox SRAM **`0x7B044000`** (`*(u32*)(0x08AA94E0 + 8)`), doorbell **`0x7C140750`** / **`0x7C140760 bit 0`**, mount-detect GPIO **`0x7F080C00 bit 4`** (`0x064AC6D4`). |
| **`0x7B000000`** | **TRUE 5-Axis IBIS Controller (`0x7B` Coprocessor #0)** + **SPI2 `0x7F042000`** | Control context **`0x08A9DB90`** (`+0x4C` = TX mailbox ptr, `+0x50` = RX mailbox ptr, `+0x58` = extended SRAM ptr inside **`0x7B004000`**), managed by `0x0652E8C0`, `0x06549250`, and `0x06637800..0x0663BB48`. |

### 2.2 L-Mount Hardware Mailbox (`0x7B044000`) & `"LDAFR"` Wire Framing `[反汇编]`

#### Mailbox SRAM Layout (`*(u32*)(0x08AA94E0 + 8) == 0x7B044000`)
- `+0x00..+0x10`: 5 GPIO pinmux/pad configuration addresses (`0x7F081C10`, `0x7F081C1C`, `0x7F081C28`, `0x7F080014`, `0x7F080C00`).
- `+0x14` (`u16`): Transfer word count (`<= 0x200`).
- `+0x16` (`u16`): Baud-rate tier (`3` = init `114,894 Hz` [`0x1C0CE`], `1` = mid `964,286 Hz` [`0xEB6BE`], `0` = high-speed cyclic `1,928,572 Hz` [`0x1D6D7C`]; configured via `0x064AC558/76/94 → 0x064E69F4`).
- `+0x18` (`u16`): Coprocessor opcode (`0` = TX/RX exchange, `1` = `0x064AB752`, `2` = `0x064AB76A`).
- `+0x1A..+0x419`: `u16[512]` TX frame buffer (`0x064AB614`).
- `+0x41A..+0x819`: `u16[512]` RX frame buffer (`0x064AB68C`).
- `+0x81A..+0x82E`: Completion status, IRQ flags, coprocessor state.
- **Kick / Doorbell**: `0x064AB4FC` writes `0x7C140750`; transfer trigger sets `0x7C140760 bit 0`.

#### `"LDAFR"` Wire Frame (`0x08AC93D0` TX / `0x08AC95D0` RX; Link State `0x08A67090`)
```
Byte:   0  1  2  3  4 | 5..6   7..8   9..10  11..12 13..14 |  15  | 16 .. (16 + len - 1)
       [ 'L''D''A''F''R' | hdr0   hdr1   hdr2   hdr3   hdr4  | csum |      Payload ...     ]
       └── 5B magic ───┘ └──── 5 × Big-Endian u16 header ───┘ └1B──┘ └── total len + 0x10 ──┘
```
- Magic string `"LDAFR"` located at `.rodata` `0x068FCFDC` (verified at `0x064AC3AC`, `0x064AC632`).
- Checksum verified by `0x064AC5DA..0x064AC62E`; checksum mismatch sets `*(u32*)(0x08A67090 + 4) = 1`.
- Timeout tier LUT (`0x064AC4DE`): `{0, 100, 200, 400, 1000, 2000, 3000, 5000, 10000}` ms.

#### L-Mount Packet Types (`*(u32*)(0x08E215EC + 4)`) `[反汇编]`

| Type | Builder Function | Purpose & Verified Register / Payload Map |
| :---: | :--- | :--- |
| `4` | `0x0658714C` | **Lens Register Read** — verified reads of regs `0x00FC`, `0x0204`, `0x02FF`, `0x0300`, `0x0302`, `0x0407`. |
| `5` | `0x065923E4` (22 callers) | **Lens Register Write** — verified writes to regs `0x0000`, `0x0001`, `0x0004`, `0x0005`, `0x0007`, `0x0008`, `0x000B`, `0x000C`, `0x00FC`, `0x0400`, `0x0401`, `0x0402`, `0x0800`, `0x0840`. |
| `7` | `0x0666144A` / `496` / `4CC` / `4FA` | **Direct 8-Byte Motor / Actuator Command** (immediate non-cyclic packet). |
| `9` | `0x06592446` | **50-Byte (`0x32`) Cyclic Command/Telemetry Exchange** (embeds 43B TX payload `0x08E21536`). |
| `10` | `0x06592408` | **42-Byte (`0x2A`) Cyclic Sync Exchange**. |

---

### 2.3 Direct Focus Motor Drive APIs (Focus Pull / Rack Focus / Focus Stacking) `[反汇编]`

All focus motor commands pack either into the **Type-7 direct 8-byte packet** (`0x0666144A..4FA`) or into the **43-byte cyclic TX buffer `0x08E21536`** (`0x066615F8`, `0x06661754`), then commit via `0x06661922(0x0665C897)` (which wakes the L-Mount cyclic transport task).

| API Address | Signature / Staging Inputs | Exact Disassembled Behavior |
| :--- | :--- | :--- |
| **`0x065932E4`** | `void lens_focus_move_relative(int use_cyclic)` | Reads signed **`*(s16*)(0x08E21B80 + 0x0C)`**: if `< 0`, sets `dir = 3` (near/reverse) and negates step count; if `>= 0`, sets `dir = 4` (far/forward). Fetches `speed = 0x0665AFF8()`, `param = 0x06594CAC()`. Calls **`0x066615F8(dir, steps, speed, param)`** if `use_cyclic != 0`, else **`0x0666144A(dir, steps, speed, param)`**. |
| **`0x06593336`** / **`0x06593354`** | `void focus_rel_direct(void* cb)` / `int focus_rel_cyclic(void)` | High-level wrappers that call `0x0666220E(0)`, invoke `0x065932E4(0 or 1)`, store completion callback at `*(u32*)(0x08E215EC + 0x2C)`, and commit via `0x06661922(0x0665C897)`. |
| **`0x06593280`** | `int lens_focus_move_absolute_cyclic(void)` | Reads **`target = *(u32*)(0x08E21B80 + 0x08)`** and **`speed = *(u16*)(0x08E21B80 + 0x13C)`**, calls **`0x066615F8(dir=2, speed, target, param)`** (mode `2` = absolute position), then commits via `0x06661922(0x0665C897)`. |
| **`0x06661754`** | `void pack_cyclic_focus_abs(u8 mode, u32 pos_be32, u16 speed_be16, u16 flags_be16)` | Low-level 43B cyclic TX packer (`0x08E21536`); called by `0x065928D4` and `0x06592944` using `0x090C5D30 + 0xADE`. |
| **`0x065932A0`** | `void focus_move_op3A(void* cb)` | Reads `target = *(u16*)(0x08E21B80 + 8)` and `flag = *(u8*)(0x08E21B80 + 0x12)`, calls **`0x066614CC(target, flag)`** (Type-7 opcode `0x3A`), commits via `0x06661922`. |
| **`0x0659336C`** | `void focus_move_op39(void* cb)` | Reads signed `*(s16*)(0x08E21B80 + 0x0C)` (`dir = 0` neg / `1` pos), calls **`0x06661496(|steps|, 0, dir)`** (Type-7 opcode `0x39`), commits via `0x06661922`. |
| **`0x065933A8`** | `void focus_move_home(void* cb)` | Moves focus motor to parked target `*(u32*)(0x090C5D30 + 0x39C)` via `0x0666144A(dir=2, speed=0x06661248(), target, param=3)`. |
| **`0x065933DC`** | `void lens_focus_stop(void* cb)` | **Immediate Focus Stop**: for non-Leica lenses (`[0x08E21B80+0x48] != 0x0100`), sends **`0x066614FA(0)`** (halt opcode). For Leica lenses (`0x0100`), issues `0x0666144A(dir=2, speed=0x06661248(), target=0x0665AF98(), param=3)`. |
| **`0x0664E9C8`** | `void lens_cmd_dispatch(u32 cmd_id, u32 arg1, u32 arg2)` | High-level thread-safe L-Mount RTOS command queue dispatcher (checks current task ID via `0x0672923E` against `*(u32*)0x06F490FC` and routes to `0x064AB864` in-thread or `0x064AB830` + `0x064AB938` cross-thread!). |

> **Luminol Plugin Usage Note (Focus Pull / Focus Stacking)**:
> 1. Ensure camera is in MF or AF idle (`0x090C9408 + 0xB9` = MF, or pause AF task) and lens comm is active (`*(u32*)(0x08AA9534 + 0x24) != 0`).
> 2. Read travel bounds from `near = 0x0665B02E()` and `far = 0x0665AF98()`.
> 3. For **Focus Stacking (relative micro-steps)**: write signed step count to `*(volatile int16_t*)(0x08E21B80 + 0x0C)` and call `((int(*)(void))(0x06593354 | 1))()` (cyclic relative move).
> 4. For **Cinema Rack Focus (absolute smooth pull)**: write target position to `*(volatile uint32_t*)(0x08E21B80 + 0x08)` and desired speed to `*(volatile uint16_t*)(0x08E21B80 + 0x13C)`, then call `((int(*)(void))(0x06593280 | 1))()`; call `((void(*)(void*))(0x065933DC | 1))(NULL)` to abort mid-pull.

---

### 2.4 Direct Aperture Blade Control APIs `[反汇编]`

| API Address | Signature / Staging Inputs | Exact Disassembled Behavior |
| :--- | :--- | :--- |
| **`0x065932C8`** | `int lens_aperture_drive_cyclic(void)` | Called by `0x0664EED8`. Reads `target_av = *(u16*)(0x08E21B80+0x16)`, `delta_av = *(s16*)(0x08E21B80+0x18)`, `mode = *(u8*)(0x08E21B80+0x1A)`, `param = *(u16*)(0x08E21B80+0x1C)`. Calls **`0x0666169C(target_av, delta_av, mode, param)`** and commits via `0x06661922(0x0665C897)`. |
| **`0x0666169C`** | `void pack_cyclic_aperture(u16 av, s16 delta, u8 mode, u16 param)` | Converts Panasonic internal 1/256 EV Av units ↔ L-Mount milli-EV wire units using **`0x06661056`** (to milli-EV) / **`0x06661048`** (from milli-EV), and writes into cyclic TX buffer `0x08E21536` / `0x08AA8C0C`. |
| **`0x066616F8`** | `void pack_aperture_aux(...)` | Alternate aperture blade command packer called by `0x065926DA`. |

---

### 2.5 IBIS / OIS Runtime Control & Gyro Telemetry (`0x7B000000` Coprocessor #0) `[反汇编]`

The 5-axis IBIS actuator and gyro loop runs on **`0x7B000000` (Coprocessor #0)** with mailbox SRAM at **`0x7B004000`**. ARM-side runtime control is rooted at **`0x08A9DB90`** (`+0x4C` = TX mailbox base ptr, `+0x50` = RX mailbox base ptr, `+0x58` = extended control SRAM ptr).

| Function / RAM Address | Tag | Prototype / Purpose | Exact Verified Details |
| :--- | :--- | :--- | :--- |
| **`0x0663A74C`** | `[反汇编]` | `void ibis_read_3axis_gyro_hall(u32 *x, u32 *y, u32 *z)` | Reads live 3-axis sensor telemetry from `[*(u32*)(0x08A9DB90+0x50) + 0x3B4 / 0x3B8 / 0x3BC]`! |
| **`0x0663A76A`** | `[反汇编]` | `void ibis_read_sensor_shift(u32 *pitch_out, u32 *yaw_out)` | Reads raw shift from `[*(u32*)(0x08A9DB90+0x50) + 0x8F4 / 0x8F8]` and scales by `(val << 5) / 54`. |
| **`0x06637B1A`** | `[反汇编]` | `void ibis_set_axis_gains(u32 bank, u32 mask, u32 x, u32 y, u32 z)` | Writes 3-axis IBIS gain/enable parameters into TX mailbox `+0x10C / +0x110 / +0x114` (and caches in `0x08BEE010`), clamping to `0x00989680` (`10,000,000`) when bypass flag `*(u16*)0x06306C44 bit 8` is set! |
| **`0x0663A7B8`**..**`0x0663A7F8`** | `[反汇编]` | `ibis_set_ctrl_regs(r0..r2)` | Direct setters writing `[*(u32*)(0x08A9DB90+0x4C) + 0x0C .. +0x24]` (control words for mode/centering/lock). |
| **`0x0663A78E`** | `[反汇编]` | `void ibis_trigger_axis_flags(u32 bank, int f0, int f1, int f2)` | Sets per-axis trigger flags at TX mailbox `+0x1FC`, `+0x26C`, `+0x2DC`. |
| **`0x0663B000`** / **`0x0663B33C`** | `[反汇编]` | `ibis_set_ext_params(...)` | Writes `[TX + 0x738/73C/740]` and `[TX + 0x7B8 + 4*axis]`. |
| **`0x06638964`** | `[反汇编]` | `void ibis_init_and_enable(void)` | Sets `[*(0x08A9DB90+0x58) + 0x3206] = 1`, `[+0x7810] = 0`, `*(u8*)(0x08A9DB90+5) = 1`, loads calibration from `0x063069E2` / `0x06306C42`, calls `0x06638784`, `0x06638736(1.0, 1.0, 1.0)`, and `0x06637B1A`. |
| **`0x090C9408 + 0x6E`** | `[反汇编]` | `u8 ois_ibis_mode` | Active OIS/Dual-IS/IBIS UI mode (`0..8`, mapped into MakerNote tag at `0x067A37C8..0x067A38BC` combined with lens OIS cap `0x06660260()`). |

---

## §3. Autofocus (AF / DFD) State Machine, Active AF Box & Focus Peaking

### 3.1 DFD & AF Arbiter Architecture `[反汇编]`

- **AF/DFD Mode Arbiter (`0x08AABA20`, handler `0x066642CC`, caller `0x06664348`)**:
  - `0x08AABA20 + 0x14` (`u32`): Arbiter state.
  - `0x08AABA20 + 0x18` (`void*`): Target active AF/DFD slot pointer.
  - `0x08AABA20 + 0x1C` (`void*`): Previous slot pointer.
  - Transitions execute via `0x065A254E` and `0x065A25B2`, driving the DFD hardware/algorithm control struct at **`0x08AB17A4`**:
    - `+0x02` (`u8`): `flag2`
    - `+0x03` (`u8`): `is_dfd_active`
    - `+0x04` (`u8`): `mode_changed`
    - `+0x10` (`u32`): DFD request code (`1..0x0E`)
    - `+0x14` (`u32`): secondary request parameter
    - `+0x18` (`u32`): current DFD engine state

### 3.2 AF Master State Struct (`0x08B25CAC`), AF Modes, Active AF Box & Lock Status `[反汇编]`

The main AF engine state resides in **`0x08B25CAC`** (151 literal-pool references in `03_program`), paired with companion structs **`0x08B26450`** (86 refs), **`0x08B30D20`** (122 refs), **`0x08B30ED8`** (47 refs), and the active AF ROI frame at **`0x090C7A60..0x090C7A6F`**.

| Address / Offset | Type | Tag | Field / Semantics | Verified Accessors |
| :--- | :--- | :--- | :--- | :--- |
| **`0x090C9408 + 0xB9`** | `u8` | `[反汇编]` | **Focus Mode** (AF-S / AF-C / AF-F / MF — combined with `+0xB4` in MakerNote `0x067A3664`) | `0x067A3664..0x067A3700` |
| **`0x090C9408 + 0xBF`** | `u8` | `[反汇编]` | **AF Area Mode** (`0..5`: Face/Eye/Body/Animal, Tracking, 225-Area, Zone, 1-Area, Pinpoint) | `0x067A36xx..0x067A37xx` |
| **`0x090C7A60`** | `u32` | `[反汇编]` | **AF Coordinate Space Frame Width (`frame_w`)** | Read by `0x0659E8FE`, `0x0659D3C2` |
| **`0x090C7A64`** | `u32` | `[反汇编]` | **AF Coordinate Space Frame Height (`frame_h`)** | Read by `0x0659E912`, `0x0659D3D8` |
| **`0x090C7A68`** | `u16` | `[反汇编]` | **Active AF Box `x`** (normalized Q8: `(x << 8) / frame_w` in `0x0659D3BA`, `0x0659E8FC`) | `0x0659D3BA`, `0x0659E8FC` |
| **`0x090C7A6A`** | `u16` | `[反汇编]` | **Active AF Box `y`** (normalized Q8: `(y << 8) / frame_h` in `0x0659D3CC`, `0x0659E90C`) | `0x0659D3CC`, `0x0659E90C` |
| **`0x090C7A6C`** | `u16` | `[反汇编]` | **Active AF Box `w`** (normalized Q8: `(w << 8) / frame_w` in `0x0659D3E0`) | `0x0659D3E0..EE` |
| **`0x090C7A6E`** | `u16` | `[反汇编]` | **Active AF Box `h`** (normalized Q8: `(h << 8) / frame_h` in `0x0659D3F0`) | `0x0659D3F0..FC` |
| **`0x08B25CAC + 0x5A4`** | `u32` | `[反汇编]` | AF-S / AF-C tracking sub-state (`1` or `2` blocks MF ring override at `0x064A13E2`) | `0x064A13E2` |
| **`0x08B25CAC + 0x5AC`** | `u32` | `[反汇编]` | **AF Lock / Run State Machine**: `0x064A14B8()` checks `== 2` (AF hunting/active `[推测]`), `0x064A14CA()` checks `== 3` (AF-locked / confirmed `[推测]`), `0x064A14A2()` checks `== 5 \|\| 6` (continuous/tracking locked `[推测]`) | `0x064A14A2..0x064A14DA` |
| **`0x08B25CAC + 0x6D8`** | `u8` | `[反汇编]` | AF Assist / Status flag (`bit 4` checked at `0x0659E8B2`) | `0x0659E8B2` |
| **`0x08B25CAC + 0x6E0`** | `u16` | `[反汇编]` | **AF Status / In-Focus Bitmask** (`bit 1` set/cleared on focus hysteresis `0x0659E894..AC`; `bit 7` [`0x80`] set on AF complete `0x064A14EE..F6`; `bit 13` [`0x2000`] cleared at `0x06597E02..0A`) | `0x064A14EE`, `0x0659E894`, `0x06597E02` |
| **`0x08B25CAC + 0x70C`** | `s32` | `[反汇编]` | Computed AF target focus motor position (`0x0658E842`) | `0x0658E842` |
| **`0x08B25CAC + 0x714`** | `u32` | `[反汇编]` | AF completion/result pending flag (`0x06597E1E`) | `0x06597E1E` |
| **`0x08B30D20 + 0x04`** | `u16` | `[反汇编]` | AF-Area / Focus-Assist active state (`& ~0x4000 == 1` checked at `0x0659E8BC..C2`) | `0x0659E8BC` |
| **`0x08B30ED8 + 0x04`** | `u8` | `[反汇编]` | AF-Assist / Magnify sub-flag (`0x0659E8C8`) | `0x0659E8C8` |

*225-Area / Zone / 49-Area Grid Mapper*: **`0x0659D360(int16_t x_q8, int16_t y_q8, int grid_mode)`** maps normalized Q8 coordinates (`0..255`, offset by `0x15`) into a linear AF zone index:
- `grid_mode == 2`: **15×15 = 225-Area grid** (`max_idx = 14`, step `14`) `[反汇编]`
- `grid_mode == 0`: **7×7 = 49-Area grid** (`max_idx = 6`, step `30`) `[反汇编]`
- `grid_mode == 1`: **5×5 = 25-Area grid** (`max_idx = 4`, step `42`) `[反汇编]`

### 3.3 Focus Peaking Hardware Control API (`AVIO_PLANE_SetPeaking`) `[反汇编]`

Focus peaking is implemented in hardware by the AVIO display plane engine (`0x065984C0 → 0x0649823C`) with state stored in `0x08A9D4FC` and `0x08BDC3AC` / `0x08BDC3FC`.

| Function | Signature | Disassembled Details |
| :--- | :--- | :--- |
| **`0x0659833C`** | `void AVIO_PLANE_SetPeaking(uint32_t output, uint32_t thresh, uint32_t color)` | Sets peaking independently per display plane: `output` (`0` = LCD/EVF, `1` = HDMI), `thresh` (`0..5` sensitivity levels; **`6` = OFF**), `color` (`0..9` palette index). Calls helper `0x06598266` and commits HW regs via `0x065984C0 → 0x0649823C`. |
| **`0x0659E9C8`** | `void set_peaking_both(uint32_t thresh_lcd, uint32_t thresh_hdmi, uint32_t color)` | Convenience wrapper calling `AVIO_PLANE_SetPeaking(0, thresh_lcd, color)` then tail-calling `AVIO_PLANE_SetPeaking(1, thresh_hdmi, color)`! |
| **`0x06598158`** | `vAF_CalPeakingSet(type, photo, thresh)` | Computes peaking threshold (`th`), `gain`, `lpf`, `hpf` for display/photo mode; logs `"vAF_CalPeakingSet(type:%d photo:%d thresh:%d) -> th:%02x gain:%d lpf:%d hpf:%d"` (`0x06E3AB3C`) at `0x0659820E`. *(Corrects Erratum #2!)* |
| **`0x067A0700`** | Peaking UI-to-HW translator | Translates UI config (`[r4+0xA8]` = color `0..9`, `[r4+0xB8]` = display mode) and calls `AVIO_PLANE_SetPeaking([r5+0x0C], thresh, color)` at `0x067A0758`. |

#### 10-Entry Focus Peaking RGB Color Palette (`0x06E3AB0C`, 10 × 3 bytes) `[反汇编]`

| Index | Hex RGB | Color Name | Index | Hex RGB | Color Name |
| :---: | :--- | :--- | :---: | :--- | :--- |
| `0` | `#0000FD` | Blue | `5` | `#389EFF` | Sky Blue |
| `1` | `#E5922D` | Orange | `6` | `#E9DB45` | Yellow |
| `2` | `#0BA00B` | Green | `7` | `#66E600` | Lime Green |
| `3` | `#F00000` | Red | `8` | `#FF8C8C` | Pink |
| `4` | `#8296BE` | Steel Blue | `9` | `#D7D7D7` | White |

### 3.4 RTOS Tasks Owning Lens, AF/DFD & XM4 Subsystems `[反汇编]`

Cross-referenced against the 287-task RTOS task table (`RTOS_KERNEL_TASKS_AND_IPC.md`):

| Subsystem | Task IDs (TID) | Entry Function(s) | Priority / CPU | Role `[反汇编]` |
| :--- | :--- | :--- | :--- | :--- |
| **L-Mount Bus (`0x7B04`)** | TID `59..62` | `0x064AAA26..0x064AAEEA` | prio 34 | Coprocessor #1 L-Mount IPC & cyclic workers |
| **L-Mount Transport** | TID `158..162` | `0x064AB95C..0x064AB9EA` | prio 15/16/201 | L-Mount command queue (`0x064AB830/64`) & ISR waiters |
| **Lens Manager / Adapter** | TID `174`, `243` | `0x0658B6B8`, `0x0670EA50` | CPU1 (prio 13) | High-level lens init, adapter DB & focus control state |
| **AF / Peaking / Arbiter** | TID `19`, `79..121`, `122` | `0x06598E4E`, `0x06664FE0`, `0x0676B7F2` | prio 43 / prio 2 (43-worker pool) / CPU0 | AF/DFD real-time evaluation, sensor/lens sync & peaking |
| **CEVA-XM4 (`hudet`)** | TID `5`, `6`, `30`, `63`, `64`, `149..151`, `153`, `154` | `0x067E3682`, `0x067F40B0`, `0x067F3C20`, `0x063BCC7E/DABE`, `0x063BCF7A..D52E`, `0x06797534` | prio 90 / 93 | XM4 firmware load, CDNN job dispatch (`0x06F498F4`), bounding-box post-processing & tracking |

---

## §4. Real-Time CEVA-XM4 (`hudet` / CDNN) Subject Detection Bounding-Box Interface

### 4.1 Hardware MMIO (`0x7C01F000`) & Firmware / Network Memory Map `[反汇编]`

The CEVA-XM4 vision DSP is controlled via driver vtable **`0x08AA7EFC`** (`vtable[0..5] = 0x067B6341, 6409, 6457, 64AD, 64C1, 64D3`, bound by `0x067B64EE`), which accesses hardware MMIO base **`0x7C01F000`** (`0x067C14B6..0x067C1628`):

| MMIO Address | Accessor | Function `[反汇编]` |
| :--- | :--- | :--- |
| `0x7C01F018` | `0x067C15C6` | XM4 Run / Stall control (`bit 0`) |
| `0x7C01F020` | `0x067C15E4` | XM4 Status (`bit 4` = active, `bit 3` = state `2` vs `1`) |
| `0x7C01F03C` | `0x067C14BC` | XM4 Soft Reset pulse (`bit 0`) |
| `0x7C01F050` | `0x067C14E4`, `0x067C150E` | Interrupt enable/mask (`bits 2, 3`) |
| **`0x7C01F070`** | **`0x067C14B6`** | **XM4 Shared-DRAM Job Descriptor Physical Address Register** (written with `[r5+0x10]`) |
| `0x7C01F080`, `0x7C01F084` | `0x067C14E4..15C4` | Interrupt vector & doorbell kick (`0x7C01F084 bit 0` pulsed by `0x067C1598`) |
| `0x7C01F100`, `140`, `1C0`, `1C4`, `1CC` | `0x067C1538..94` | XM4 clock / power / execution gate |

#### Firmware & CDNN Weights Load Map (`0x067E07FE..0x067E084E`, Context `0x08AA7AD8` → `0x09111750`) `[反汇编]`

| Binary Component | Source SVA | Size | Target Physical / RAM Address | Context Pointer |
| :--- | :--- | :--- | :--- | :--- |
| `hm_c_prog` | `0x439A0000` | `0x20000` (128 KiB) | **`0x83E90000`** *(Erratum #3!)* | Hardcoded `[0x067E0860]` |
| `hm_d_prog` | `0x439C0000` | `0x40000` (256 KiB) | **`0x83EA0000`** | Hardcoded |
| `hm_c_ddr` | `postboot` | — | **`0x84268000`** (+`0x40` header skip) | XM4 core C DRAM |
| `hm_d_ddr` | `postboot` | — | **`0x84568000`** (+`0x40` header skip) | XM4 core D DRAM |
| **`hm_d_nw`** (6-class CDNN) | `postboot` | 4 MiB | `[0x08AA7AD8 + 0x0C]` → `[0x09111750 + 0x28]` | Person, Face, Animal, Animal Face, Bird, Bird Face |
| **`hm_d_nw_sng`** (2-class CDNN) | `postboot` | 4 MiB | `[0x08AA7AD8 + 0x10]` → `[0x09111750 + 0x30]` | Person, Face only |
| Work / Raw Result Buffer | alloc | — | `[0x08AA7AD8 + 0x14]` | Holds 256B job desc & 960B raw output |

---

### 4.2 Exact 6-Class (`hm_d_nw`) vs 2-Class (`hm_d_nw_sng`) Mode Selector `[反汇编]`

Every detection frame, the ARM-side pipeline decides which CDNN network runs on CEVA-XM4 via this exact chain:

1. **Decision Function `0x06703208(const void *cam_state /* 0x090C9408 */)`**:
   - Reads `mode = *(u8*)(0x090C9408 + 0x4C)`:
     - If `mode == 8`: returns **`1`** (`hm_d_nw` 6-class) iff `*(u8*)(0x090C9408 + 0x216) == 1` (Animal Detect enabled).
     - If `mode == 6 || mode == 0x11`: returns **`1`** (`hm_d_nw` 6-class) iff `*(u8*)(0x090C9408 + 0x249) == 2`.
     - Otherwise: returns **`0`** (`hm_d_nw_sng` 2-class).
2. **Global Mode Flag `*(volatile uint32_t *)0x08A9FE78`** (`0x08A9FE4C + 0x2C`):
   - Written at `0x0670318E` (`1`) or `0x06703192` (`0`), read by getter **`0x067030E0()`**.
3. **Job Submission in `0x063BD3F0` → TID 5 (`0x067E3618..0x067E3630`)**:
   - Copies `0x067030E0()` into `[msg + 0x48]`.
   - At **`0x067E3618`**: if `[msg + 0x48] != 0`, loads `[0x09111750 + 0x28]` (**`hm_d_nw` 6-class**) into `job_desc + 0x20`; else loads `[0x09111750 + 0x30]` (**`hm_d_nw_sng` 2-class**) into `job_desc + 0x20`!

#### Shared-DRAM Job Descriptor (`r4`, 256 Bytes, submitted via `0x067E35EA → 0x067FC2F4`) `[反汇编]`

| Offset | Type | Field | Notes |
| :--- | :--- | :--- | :--- |
| `+0x00` | `u16` | `in_width` | Input tensor width (typically `384` / `0x180`) |
| `+0x02` | `u16` | `in_height` | Input tensor height (typically `256` / `0x100`) |
| `+0x04` | `u16` | `in_stride` | Input line stride |
| `+0x06` | `u16` | `in_format` | `0x100` |
| `+0x10` | `u32` | `in_img_phys` | DMA physical address of downscaled YUV/RGB input frame |
| `+0x20` | `u32` | `cdnn_nw_phys` | Active network weights (`hm_d_nw` or `hm_d_nw_sng`) |
| `+0x30` | `u32` | `out_boxes_phys` | Pointer to 960-byte (`0x3C0`) raw XM4 output buffer |

---

### 4.3 Complete 3-Stage Bounding-Box Result Pipeline & Exact C Structs `[反汇编]`

#### Stage 1: Raw CEVA-XM4 Shared-DRAM Output (`[job_desc + 0x30]`, `0x3C0` = 960 Bytes = `60 × 16 B`)
Parsed directly by **`0x067E3572`**:
```c
// [反汇编] Parsed by 0x067E3572 (60 entries × 16 bytes = 960 bytes)
typedef struct __attribute__((packed)) {
    uint32_t class_id;  // 0=empty, 1=person, 2=person_face, 3=animal, 4=animal_face, 5=bird, 6=bird_face
    uint16_t x1;        // Left coordinate (in XM4 input image space)
    uint16_t y1;        // Top coordinate
    uint16_t x2;        // Right coordinate
    uint16_t y2;        // Bottom coordinate
    float    score;     // IEEE-754 float32 confidence in [0.0f, 1.0f]
} xm4_raw_box_t;        // sizeof == 16 bytes
```

#### Stage 2: Intermediate RTOS Delivery (`0x067E3572` → `[r6+0x50]` `60 × 24 B` → Callback `0x067F35F2` `40 × 16 B`)
- `0x067E3572` writes `max_boxes = 60` at `[out + 0x0C]` and converts each box into 24 bytes at `[out + 0x10 + 24*i]`:
  `{ u32 class_id, u32 x, u32 y, u32 w (x2-x1), u32 h (y2-y1), u16 score_q16 (score * 65535.0f) }`.
- Filtered into 40 boxes (`40 × 16 B`: `{ u8 class_id, pad, u16 x1, u16 y1, u16 x2, u16 y2, float32 score }`) via ping-pong work buffers at `0x08D30E54` and delivered to callback `0x067F35F2`.

#### Stage 3: Live Global RTOS Bounding-Box Struct (`0x08D0E488`, 824 Bytes) & Active Selected Target (`0x08D30714`, 16 Bytes)
Written every live-view frame by **`0x06768D60`** (gated by `*(volatile uint8_t *)0x08AA7A9C != 0`). **This is the primary zero-overhead struct for real-time Luminol plugins!**

```c
// [反汇编] Live Real-Time CEVA-XM4 Subject Detection Result Struct @ 0x08D0E488 (0x338 = 824 bytes)
// Populated every frame by 0x06768D60 when *(uint8_t*)0x08AA7A9C != 0.

#define XM4_DETECT_ENABLE_FLAG  (*(volatile uint8_t  *)0x08AA7A9C) // [反汇编]
#define XM4_6CLASS_MODE_FLAG    (*(volatile uint32_t *)0x08A9FE78) // [反汇编] 1=hm_d_nw (6-cls), 0=hm_d_nw_sng (2-cls)
#define XM4_LIVE_RESULT_ADDR    0x08D0E488                         // [反汇编]
#define XM4_ACTIVE_TARGET_ADDR  0x08D30714                         // [反汇编]

typedef enum {
    XM4_CLS_NONE        = 0,
    XM4_CLS_PERSON      = 1,
    XM4_CLS_PERSON_FACE = 2,
    XM4_CLS_ANIMAL      = 3, // Only emitted when XM4_6CLASS_MODE_FLAG == 1 (hm_d_nw)
    XM4_CLS_ANIMAL_FACE = 4, // Only emitted when XM4_6CLASS_MODE_FLAG == 1 (hm_d_nw)
    XM4_CLS_BIRD        = 5, // Only emitted when XM4_6CLASS_MODE_FLAG == 1 (hm_d_nw)
    XM4_CLS_BIRD_FACE   = 6, // Only emitted when XM4_6CLASS_MODE_FLAG == 1 (hm_d_nw)
} xm4_class_id_t;

typedef struct __attribute__((packed)) {
    uint8_t  class_id;     // +0x00: xm4_class_id_t (0 = unused slot)
    uint8_t  _pad01;       // +0x01
    uint16_t x1;           // +0x02: Left   (in [0..img_w])
    uint16_t y1;           // +0x04: Top    (in [0..img_h])
    uint16_t x2;           // +0x06: Right  (in [0..img_w])
    uint16_t y2;           // +0x08: Bottom (in [0..img_h])
    uint8_t  score_pct;    // +0x0A: Confidence 0..100 (clamped score * 100.0f)
    uint8_t  flags;        // +0x0B: Detection flags
    uint8_t  track_state;  // +0x0C: Tracking state
    uint8_t  _pad0d;       // +0x0D
} xm4_rtos_box_t;          // sizeof == 14 bytes (0x0E)

typedef struct __attribute__((packed)) {
    uint32_t       frame_seq;       // +0x000: Monotonic frame sequence number
    uint32_t       meta_flags;      // +0x004: Frame metadata flags
    uint16_t       img_w;           // +0x008: Coordinate space width
    uint16_t       img_h;           // +0x00A: Coordinate space height
    xm4_rtos_box_t boxes[40];       // +0x00C..+0x23B: 40 × 14B = 560 bytes (0x08D0E494 + 14*i)
    uint8_t        _pad23c[4];      // +0x23C..+0x23F
    uint8_t        crop_meta[22];   // +0x240..+0x255: Copied from 0x08D0EAF8 (+0x248 u16 crop_w: 480/406/360/270, +0x24C u16 crop_h)
    uint8_t        hist_bank[5][45];// +0x256..+0x336: 225B color histogram bank for 5 tracked subjects (matched by 0x06769154)
    uint8_t        _pad337;         // +0x337
} xm4_live_result_t;                // sizeof == 0x338 (824 bytes)

// [反汇编] Active Selected AF Subject Target @ 0x08D30714 (16 bytes, updated by 0x067691C6)
typedef struct __attribute__((packed)) {
    uint8_t  _unk00;       // +0x00
    uint8_t  valid;        // +0x01: 1 = active target locked/selected, 0 = none
    uint16_t x1;           // +0x02
    uint16_t y1;           // +0x04
    uint16_t x2;           // +0x06
    uint16_t y2;           // +0x08
    uint16_t _unk0a;       // +0x0A
    uint16_t _unk0c;       // +0x0C
    uint16_t track_id;     // +0x0E: Tracking ID / target age counter
} xm4_active_target_t;     // sizeof == 16 bytes
```

#### Minimal Real-Time Reader Snippet for Luminol Plugins
```c
static void read_xm4_subjects(void) {
    if (!XM4_DETECT_ENABLE_FLAG) return;
    const volatile xm4_live_result_t *res = (const volatile xm4_live_result_t *)XM4_LIVE_RESULT_ADDR;
    uint32_t seq1 = res->frame_seq;
    // Snapshot img_w, img_h and all active boxes (class_id != 0)
    for (int i = 0; i < 40; i++) {
        uint8_t cls = res->boxes[i].class_id;
        if (cls >= XM4_CLS_PERSON && cls <= XM4_CLS_BIRD_FACE) {
            uint16_t x1 = res->boxes[i].x1, y1 = res->boxes[i].y1;
            uint16_t x2 = res->boxes[i].x2, y2 = res->boxes[i].y2;
            uint8_t  conf = res->boxes[i].score_pct; // 0..100%
            // Normalize to OSD overlay using res->img_w / res->img_h
            (void)x1; (void)y1; (void)x2; (void)y2; (void)conf;
        }
    }
    const volatile xm4_active_target_t *tgt = (const volatile xm4_active_target_t *)XM4_ACTIVE_TARGET_ADDR;
    if (tgt->valid && res->frame_seq == seq1) {
        // Active AF-selected subject box: (tgt->x1, tgt->y1) .. (tgt->x2, tgt->y2), ID = tgt->track_id
    }
}
```

---

## §5. Comprehensive Errata Table Against Existing `/work/notes/` Documentation

All discrepancies below were directly proven via ARM/Thumb-2 disassembly of the decrypted V2.90 binaries `[反汇编]`:

| # | Document & Location | Existing (Erroneous) Claim | Binary-Verified Truth `[反汇编]` |
| :---: | :--- | :--- | :--- |
| **1** | `POSTBOOT_IMAGING_VIDEO_LENS.md` §4.1 L278; `SOC_HARDWARE_AND_MMIO_MANUAL.md` §7.4 | `0x7B193400..4B` (`0x067091F2`, `0x06709580..0x0670B20C`, `0x08AB197C`, `0x090CD27C/3D6`, `0x7F080814`, `0x7B196990`) is the **L-Mount Lens Serial Bus**. | **`0x7B193400` is the Sony IMX410 CMOS Sensor 4-wire serial bus** (table `0x06FC2F44`: 23 readout modes × 157/115 16-bit regs `0x0001..0x079F`, prefix `0x81`, exposure `0x22..0x25`, LCG/HCG dual-gain `0x58`; `0x7F080814` = sensor XCLR; `0x7B196990` = sensor TG/VSync). **True L-Mount Bus = `0x7B040000` (Coproc #1)**, mailbox `0x7B044000`, doorbell `0x7C140750/60`, INTIDs `183/185`, mount GPIO `0x7F080C00 bit 4`, `"LDAFR"` framing. **True IBIS = `0x7B000000` (Coproc #0)** + SPI2 `0x7F042000`. |
| **2** | `POSTBOOT_IMAGING_VIDEO_LENS.md` §4.2 L308 | Lists `AF_CalPeakingSet` function at `0x06E3AB3D`. | `0x06E3AB3C` is the `.rodata` ASCII format string `"vAF_CalPeakingSet(type:%d photo:%d thresh:%d) -> th:%02x gain:%d lpf:%d hpf:%d"`. Actual code: **`vAF_CalPeakingSet` @ `0x06598158`**, **`AVIO_PLANE_SetPeaking` @ `0x0659833C`**, dual-output wrapper **`0x0659E9C8`**, 10-entry RGB palette **`0x06E3AB0C`**. |
| **3** | `DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` §4.2 L538 & L563 | Claims `hm_c_prog` loads to `0x83E80000`. | `0x067E07FE` loads `hm_c_prog` (`0x20000` B) to **`0x83E90000`** (`[0x067E0860] = 0x83E90000`) and `hm_d_prog` (`0x40000` B) to **`0x83EA0000`** (confirming `POSTBOOT_IMAGING_VIDEO_LENS.md` L307). |
| **4** | `POSTBOOT_IMAGING_VIDEO_LENS.md` §4.1 L283 | Describes `0x06F4B4DC` as terminated solely by `0xFFFF` at `+4` (`id`). | Forward lookup `0x065B19F0(id)` stops at entry `[13]` (`info=0x0100, id=0xFFFF`), while inverse lookup **`0x065B19D8(info)`** checks `info == 0xFFFF` across all **17 entries** `[0..16]` (`0x06F4B4DC..0x06F4B55C`, covering `0x0100` Leica, `0x0101` Panasonic, `0x0102` Sigma/Alliance). |
| **5** | `POSTBOOT_IMAGING_VIDEO_LENS.md` §4.1 L282 | Describes `0x090C5D30 + 0x614` as "Lens mounted / communication active flag". | `+0x610` (`0..2`) and `+0x614` (`0..4`) are the **AF/MF Focus Control State Machine** (`0x06707B20..0x067080A8`, assert codes `0x1215..0x121A`). Physical mount detect is GPIO `0x7F080C00 bit 4` (`0x064AC6D4`), active comm flag is `*(u32*)(0x08AA9534 + 0x24)`, and mount/comm state is `*(u32*)(0x090C5D30 + 0x4D4)` (`0..0x10`). |

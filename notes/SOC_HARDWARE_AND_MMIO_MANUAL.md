# Panasonic LUMIX DC-S5 (MC801 / V2.90) SoC Hardware & MMIO Datasheet (`panasonic,pvc03v` / Venus Engine)

> **Document Purpose**: Binary-verified hardware & MMIO engineering reference sufficient for an independent firmware team to bring up, drive, or emulate the `panasonic,pvc03v` (Venus Engine) SoC on the Panasonic LUMIX DC-S5 (`MC801`, firmware V2.90).  
> **Verification Sources (Read-Only)**: Official decrypted V2.90 images (`loader1.bin`, `loader2.bin`, `loader3.bin`, `dram_sleep.bin`, `program.bin`, `postboot1.bin`, `postboot3.bin`, `postboot5.bin`, `zboot.bin`, `dtb.bin`), installed flash image (`s5_flash_image3.bin`), live RAM/page-table dumps (`mmu_l1_table.bin`, `s5_program_ram.bin`), and cross-audit against `/work/notes/*.md`, `/work/qemu/pvc03v.c`, and `/work/playground/Luminol/docs/reference/hardware-and-fw.md`.  
> **Evidence Tags**: `[反汇编]` = static ARM/Thumb-2 disassembly & ROM table extraction; `[DTB]` = decompiled `dtb.bin`; `[真机转储]` = live camera RAM / NAND / MMU dump; `[推测]` = engineering inference explicitly bounded by binary evidence.

---

## Table of Contents
1. [SoC Architecture, CPU Cluster & Memory Map Summary](#1-soc-architecture-cpu-cluster--memory-map-summary)
2. [Complete GIC-400 Interrupt Controller & 448-INTID Map](#2-complete-gic-400-interrupt-controller--448-intid-map)
3. [Exhaustive SoC MMIO Peripheral Aperture Map](#3-exhaustive-soc-mmio-peripheral-aperture-map)
4. [GPIO / Pinmux (`0x7F080000..0x7F084FFF`), EXTI (`0x7F085000..0x7F087FFF`) & PMIC GPIO](#4-gpio--pinmux-0x7f0800000x7f084fff-exti-0x7f0850000x7f087fff--pmic-gpio)
5. [Synchronous 3-Bank ADC (`0x7F030000 / 1000 / 2000`) & Calibration Thresholds](#5-synchronous-3-bank-adc-0x7f030000--1000--2000--calibration-thresholds)
6. [SP804 Dual Timers (`0x7F020000..0x7F02C020`, 13 Pairs / 26 Channels)](#6-sp804-dual-timers-0x7f0200000x7f02c020-13-pairs--26-channels)
7. [Serial Buses: PL022 SPI (7ch), I²C (5ch), PL011 UART (5ch) & Dedicated Serial (`0x7B193400`)](#7-serial-buses-pl022-spi-7ch-ic-5ch-pl011-uart-5ch--dedicated-serial-0x7b193400)
8. [Boot, Reset, Clock, Dual-Channel LPDDR4 & `dram_sleep` Hardware Sequences](#8-boot-reset-clock-dual-channel-lpddr4--dram_sleep-hardware-sequences)
9. [Errata & Discrepancies Against Existing Repository Documentation](#9-errata--discrepancies-against-existing-repository-documentation)

---

## 1. SoC Architecture, CPU Cluster & Memory Map Summary

- **SoC / CPU Complex** `[反汇编][DTB][真机转储]`:
  - `compatible = "panasonic,pvc03v"`, 4× **ARM Cortex-A7 r0p2** (ARMv7-A, VFPv4-D32 + NEONv2, 64 B L1 D-cache line).
  - Asymmetric 3+1 AMP split:
    - **CPU0..CPU2 (`MPIDR & 3 = 0, 1, 2`)**: ThreadX SMP + μITRON/T-Kernel OSAL (`program.bin` @ `0x06280000`, `postboot1/3/5`).
    - **CPU3 (`MPIDR & 3 = 3`)**: ARM Linux 3.18.18 SMP (`zImage` @ `0x82300000`, DTB @ `0x822FF000`, exclusive RAM `0x80200000..0x83100000`, 47 MiB; `slram0` `0x83100000 + 3 MiB`, `slram1` `0x83400000 + 10 MiB`).
- **Master Clock Tree** `[DTB][反汇编]`:
  - `tim_clk` (`fixed-clock`): **`27,000,000 Hz`** (`0x019BFCC0`, verified both in `dtb.bin` and in `program.bin @ 0x06554DC6` `us * 27`).
  - `apb_pclk` (`fixed-clock`): **`13,500,000 Hz`** (`0x00CDFE60` = `tim_clk / 2`, drives PL011 UARTs and SP804 APB interfaces).
  - SDHCI `max-frequency`: **`49,500,000 Hz`** (`0x02F34F60` in `dtb.bin`).
- **MMU & 2 GiB LPDDR4 Address Architecture** `[反汇编][真机转储]`:
  - `loader3.bin @ 0x04CC..0x10CC` builds 4 identical 16 KiB 1 MiB-section L1 page tables at `0x86270000 / 0x86274000 / 0x86278000 / 0x8627C000` (`DACR = 0xFFFFFFFF`, `XN = 0` everywhere):
    - `0x00000000..0x3FFFFFFF` (1 GiB): Bank 0 DDR **Cached WBWA Shareable RWX** (descriptor flags `+0x15C06`).
    - `0x40000000..0x7FFFFFFF` (1 GiB): **Device / Strongly-Ordered** (`+0x02002`) — SoC MMIO (`0x70000000..0x7FFFFFFF`), on-chip SRAMs, and software-only NAND FTL SVA namespace (`0x40000000..0x46AC0000`). **Bank 1 DDR has NO low-VA alias here** (`0x06FF11B0` marks it `0x0000DEAD`).
    - `0x80000000..0xBFFFFFFF` (1 GiB): Bank 0 DDR **Uncached / Non-cacheable alias** (`+0x11C02`, physical bit 31 ignored by Bank 0 memory controller).
    - `0xC0000000..0xFFFFFFFF` (1 GiB): Bank 1 DDR **Uncached** (`+0x11C02`, sole CPU-accessible window for Bank 1).
  - **DMA Window Table (`0x06FF11B0`)** `[反汇编]`: `entry0 = {size=0x40000000, low=0x00000000, cpu=0x00000000, dma_base=0x80000000}`, `entry1 = {size=0x40000000, low=0x40000000, cpu=0x0000DEAD, dma_base=0xC0000000}`. All RTOS DMA APIs require `bit31 = 0` low-domain addresses.

---

## 2. Complete GIC-400 Interrupt Controller & 448-INTID Map

### 2.1 GIC-400 Architecture & Per-Core Banked Offsets `[DTB][反汇编]`

Unlike standard single-window Cortex-A7 GIC-400 layouts, `pvc03v` exposes **per-core banked GICD and GICC windows** spaced by **`cpu-offset = 0x8000`** (`32 KiB`):

| Core (`MPIDR & 3`) | GICD Base (`GIC Distributor`) | GICC Base (`GIC CPU Interface`) | `GICD_SGIR` | `GICD_CPENDSGIR0` |
| :---: | :---: | :---: | :---: | :---: |
| **CPU0** (RTOS) | `0x70001000` | `0x70002000` | `0x70001F00` | `0x70001F10` |
| **CPU1** (RTOS) | `0x70009000` | `0x7000A000` | `0x70009F00` | `0x70009F10` |
| **CPU2** (RTOS) | `0x70011000` | `0x70012000` | `0x70011F00` | `0x70011F10` |
| **CPU3** (Linux) | `0x70019000` | `0x7001A000` | `0x70019F00` | `0x70019F10` |

- **Total Interrupts**: **448 INTIDs (`0..447`)** — `0..15` SGIs, `16..31` PPIs, `32..447` (**416 SPIs**, SPI `0..415`) `[反汇编]`.
- **RTOS Low-Level GIC Primitives (`program.bin`, ARM mode)** `[反汇编]`:
  - `0x068E7EC4`: `uint32_t gicc_read_iar(void)` — reads `*(u32*)(0x70002000 + core*0x8000 + 0x0C)`.
  - `0x068E7EE8`: `void gicc_write_eoir(uint32_t iar)` — writes `*(u32*)(0x70002000 + core*0x8000 + 0x10)`.
  - `0x068E7F0C`: `void gicd_send_sgi(uint32_t sgi_id, uint32_t target_mask, uint32_t filter)` — writes `(sgi_id&0xF) | ((target_mask&0xF)<<16) | ((filter&0xF)<<24)` to `0x70001F00 + core*0x8000`.
- **RTOS IRQ Dispatch Chain** `[反汇编]`:
  1. Hardware IRQ vector `0x00000018` (`loader3.bin`) → `0x0000004C` → `0x06280000` (`ldr pc, [pc, #0x70]`) → **`0x068F9A0C`** (ARM IRQ prologue, branches to `0x068F9C1C`, returns to `0x068F9A10`).
  2. `0x068F9A10..0x068F9A7C`: saves `FPSCR` + `d0..d31` (full VFPv4/NEON context!), reads `GICC_IAR` (`0x068E7EC4`), strips CPUID (`bic r0, r0, #0x1C00`), increments per-core interrupt nesting counter (`0x000209C0 + core*4`), calls **`blx 0x065DD080(intid)`**, writes `GICC_EOIR` (`0x068E7EE8`), restores `d0..d31` + `FPSCR`, branches to `0x068F9AAC` (ThreadX IRQ exit & reschedule).
  3. **`0x065DD080` (`rtos_irq_dispatch`, Thumb)** `[反汇编]`: Bounds-checks `intid < 0x1C0` (448), indexes 8-byte table at **`0x09119760`** (`struct { uint32_t inhatr; void (*inthdr)(void); }[448]`, literal @ `0x065DD0F8`), and calls `inthdr()` if non-NULL.
  4. **`0x065DD09C` (`def_inh(intno, pk_dinh)`, Thumb)** `[反汇编]`: Acquires SMP spinlock (`0x068F8CB4`), populates `0x09119760[intno]`, releases spinlock (`0x068F8D44`). All 448 INTIDs (`0..447`) are statically registered at boot in one contiguous block **`0x063B4812..0x063B7090`** (448 direct `BL 0x065DD09C` calls). Unused INTIDs point to unique 2-byte `bx lr` (`0x4770`) stubs; **189 / 448 INTIDs** have active ISRs!

### 2.2 `loader3.bin + 0x6978` GIC Configuration Table (Exact Format & Complete Routing Summary) `[反汇编]`

Disassembly of `loader3.bin @ 0x10E8..0x1138` (Thumb) proves the **exact table geometry and register writes**:

- **Location & Size**: `loader3.bin` file offset **`0x6978..0x6FF7`** (`0x680 = 1,664` bytes), **exactly `0x1A0 = 416` entries** (INTIDs `32..447`, immediately followed at `0x6FF8` by the 26-entry SP804 base address table).
- **Entry Struct (4 bytes, packed)**:
  ```c
  struct gic_spi_cfg {
      uint16_t intid;        // +0: 32..447 (0x0020..0x01BF), informational (loop indexes 0..415)
      uint8_t  target_mask;  // +2: written verbatim to GICD_ITARGETSR[32 + i] @ (0x70001820 + i)
      uint8_t  icfgr_2bit;   // +3: packed 4-per-byte into GICD_ICFGR[2 + i/4] @ (0x70001C08 + i/4)
                             //     after masking existing byte &= 0x55:
                             //     0x00 = Level-sensitive (high), 0x02 = Rising-edge triggered
  };
  ```
- **Note**: `loader3.bin` does **NOT** configure `GICD_IPRIORITYR` or `GICD_ISENABLER` from this table; individual drivers enable SPIs dynamically via `0x0658BB3E` / `0x0658BADA` (GIC enable/clear) and `0x064A8EF2` (`0x70001100`).

#### Distribution of All 416 SPIs in `loader3.bin + 0x6978` `[反汇编]`

| Target CPU Mask | Core Owner | Trigger (`byte3`) | Count | INTID Ranges (`SPI = INTID - 32`) |
| :---: | :--- | :---: | :---: | :--- |
| **`0x01`** | **CPU0 (RTOS)** | `0x00` (Level) | 192 | `32..34, 70..84, 86..90, 93..113, 115..143, 150..159, 174, 187..188, 282..286, 288..296, 304..315, 348, 352..379, 384..387, 400..401, 403..447` |
| **`0x01`** | **CPU0 (RTOS)** | `0x02` (Edge) | 210 | `35..55, 60, 62..69, 144..149, 160..173, 175..181, 183..186, 189..255, 259..281, 287, 297..303, 316..347, 349..351, 380..383, 388..399` |
| **`0x02`** | **CPU1 (RTOS)** | `0x02` (Edge) | 2 | **`61`** (SP804 Timer #25 MSHUT), **`182`** (`0x7B` Coprocessor #0 mailbox) |
| **`0x02`** | **CPU1 (RTOS)** | `0x00` (Level) | 1 | **`402`** (GPIO EXTI2, `0x7F085008`, `0x0652E7F0`) |
| **`0x04`** | **CPU2 (RTOS)** | `0x00` (Level) | 4 | **`114`** (DMAC1 ch 2, `0x7F00102C bit2`), **`256, 257, 258`** (DMP SMAPH-H GPU Render / Surf / BLT) |
| **`0x08`** | **CPU3 (Linux)** | `0x00` (Level) | **7** | **`56, 57`** (SP804 `timer@7f02a000`), **`58, 59`** (SP804 `timer@7f02b000`), **`85`** (PL011 `uart@7f050000`), **`91, 92`** (SDIO `sdio@7c304000` MT6630 Wi-Fi/BT) |

> **Critical AMP Design Fact** `[反汇编][DTB]`: **Only 7 SPIs** route to CPU3 (Linux). `dtb.bin` exposes `56/57` (`SPI 24/25`), `85` (`SPI 53`), and `91/92` (`SPI 59/60`) as `status="okay"`; `58/59` (`SPI 26/27`, `0x7F02B000`) are additionally reserved for CPU3 in `loader3`. USB DWC3 (`SPI 119 = INTID 151` & `SPI 393 = INTID 425`), UART1..4, and SDIO0/1 are `disabled` in DTB and routed to `CPU0` (`0x01`).

### 2.3 Complete Active RTOS IRQ Map (All 189 Active INTIDs) `[反汇编]`

| INTID(s) | SPI(s) | CPU | Trig | Registered ISR VA | Target / Callee VA | Hardware Peripheral / Subsystem |
| :--- | :--- | :-: | :-: | :--- | :--- | :--- |
| **`14`** | SGI 14 | All | — | `0x064969C1` | `0x064A8EC0 -> 0x064AC114` | **RTOS ↔ Linux ICC SGI** (shared memory `0x80121000`, `GICD_ISENABLER` `0x70001100`) |
| **`15`** | SGI 15 | All | — | `0x064969C7` | `0x064A8580(0xF)` | **CPU Park / Halt SGI** (disables per-core GICC, clears `0x7C160148` core bit, WFI) |
| **`36..55`** | SPI `4..23` | CPU0 | Edge | `0x064969F5..A67` | `0x06554DA0(0..19)` | **SP804 Timers #0..#19** (`0x7F020000..0x7F029020`, see §6) |
| **`56..59`** | SPI `24..27` | **CPU3** | Level | `0x06496A6D..A7F` | `0x06554DA0(20..23)` | **SP804 Timers #20..#23** (`0x7F02A000..B020`, routed to Linux CPU3) |
| **`60`** | SPI `28` | CPU0 | Edge | `0x06496A85` | `0x06554DA0(24)` | **SP804 Timer #24** (`0x7F02C000`, `0x065867B2`) |
| **`61`** | SPI `29` | **CPU1** | Edge | `0x06496A8B` | `0x06554DA0(25)` | **SP804 Timer #25** (`0x7F02C020`, `0x0657BE42` MSHUT real-time exposure timer) |
| **`85`** | SPI `53` | **CPU3** | Level | stub (`bx lr`) | Linux `amba-pl011` | **PL011 UART0** (`0x7F050000`, Linux console `ttyAMA`) `[DTB][反汇编]` |
| **`87`** | SPI `55` | CPU0 | Level | `0x06496AC3` | `0x064A02B0` | **SDHCI Slot 1 (`A:\`)** (`0x7C300000`, DTB SPI `0x37`) |
| **`89`** | SPI `57` | CPU0 | Level | `0x06496AC9` | `0x064A02DE` | **SDHCI Slot 2 (`B:\`)** (`0x7C302000`, DTB SPI `0x39`) |
| **`91..92`** | SPI `59..60` | **CPU3** | Level | stub (`bx lr`) | Linux `panasonic,sdhci` | **SDIO Slot 3 (`0x7C304000`)** — MT6630 Wi-Fi/BT `[DTB]` |
| **`96..111`** | SPI `64..79` | CPU0 | Level | `0x06496ADD..D17` | `0x06587100` (ch0:`0x064A85FC`, ch7:`0x068C5B60`) | **DMAC0 ch 0..15** (`0x7F00002C` bit `0..15` W1C/OR ack, lock #5) |
| **`112..127`** | SPI `80..95` | CPU0 (`114`: **CPU2**) | Level | `0x06496D41..F5D` | `0x06587100` (ch9:`0x064A8AF0`) | **DMAC1 ch 0..15** (`0x7F00102C` bit `0..15`, lock #6; ch 2 INTID 114 → CPU2) |
| **`128..143`** | SPI `96..111` | CPU0 | Level | `0x06496F81..1A5` | `0x06587100` (ch7:`pb1:0x07311D94`) | **DMAC2 ch 0..15** (`0x7F00202C` bit `0..15`, lock #7) |
| **`145, 148`** | SPI `113, 116` | CPU0 | Edge | `0x064971CB, D3` | `pb3:0x0789101A, 026` | **Dual Video Codec Core 0/1** (`0x7C060000 / 0x7C070000`) |
| **`151`** | SPI `119` | CPU0 | Level | `0x064971DB` | `0x064A8BC4` | **Synopsys DWC3 USB 3.0** (`0x7C20C408`, matches DTB `0x77`) |
| **`152..156`** | SPI `120..124` | CPU0 | Level | `0x064971DF..1EF` | `pb3:0x07883EE4..0789132A` | **VCL / Video Codec Subsystem** (`postboot3` handlers) |
| **`160..162`** | SPI `128..130` | CPU0 | Edge | `0x064971F9..201` | `0x065C6A58, A92, 0C3E` | **ISP / Still Capture Pipeline Sync** (posts to `queue 0x76` / sem `0x06F49CE8`) |
| **`176`** | SPI `144` | CPU0 | Edge | `0x0649721F` | `0x064BD9CA -> 0x064BD8AC` | **Audio PCM DMA Engine** (`0x7C140600..844`) |
| **`182`** | SPI `150` | **CPU1** | Edge | `0x0649722F` | `0x0663744C` | **`0x7B` Coprocessor #0 IRQ** (checks `[0x7B004018]==1` → drives GPIO `0x7F081C58 = 1`) |
| **`183, 185`** | SPI `151, 153` | CPU0 | Edge | `0x06497233, 243` | `0x064AB5CE / 0x0653C318, 324` | **`0x7B` Coprocessor #1 / Media Sync** |
| **`192, 193`** | SPI `160, 161` | CPU0 | Edge | `0x06497253, 27D` | `0x06497252, 27C` | **Image Sensor Vertical Drive VD0 (SOF) & VD1 (EOF)** |
| **`196`** | SPI `164` | CPU0 | Edge | `0x0649728F` | `0x0649728E` | **AVIO Display Timing Generator VD Start** |
| **`209`** | SPI `177` | CPU0 | Edge | `0x064972B9` | `0x066DE646` | **ISP / Sensor Line or Diagnostic Event** (`0x08A947D8`) |
| **`213`** | SPI `181` | CPU0 | Edge | `0x064972C3` | `0x065BA45C` | **Real-Time Sensor/Timing Block `0x7B196974 / 69A0`** (`0x08AA0370`) |
| **`224, 226`** | SPI `192, 194` | CPU0 | Edge | `0x064972DB, 2F3` | `0x0648B7C4, 83C` | **AVIO LCD/EVF Frame Sync** |
| **`228`** | SPI `196` | CPU0 | Edge | `0x0649730B` | `0x064A608C` | **AVIO Mixer / Timing (`0x7C054C4C / 4E60`)** |
| **`230..233`** | SPI `198..201` | CPU0 | Edge | `0x06497311..353` | `0x0649694E / 0x0648FC8C` | **AVIO Display VD0 / VD0_END / VD1 / VD1_END** |
| **`236, 238..249`** | SPI `204..217` | CPU0 | Edge | `0x06497365..397` | `0x064A84D4..B66` | **ISP / Frontend Pipeline IRQs (`0x7C00FE60`)** (signals RTOS flags `0x5A..0x5E` & `0x0675B0F0`) |
| **`252, 253`** | SPI `220, 221` | CPU0 | Edge | `0x0649739F, 3A3` | `0x064A5FAC, 601C` | **AVIO Display Pipe 0 (`0x7C050C10/DB0/EF0`) & Pipe 1 (`0x7C052C10/DB0/EF0`)** |
| **`254, 255`** | SPI `222, 223` | CPU0 | Edge | `0x064973A7, 3AB` | `0x06517B40, B66` | **AVIO HDMI TX / CEC Block (`0x7C057000`)** |
| **`256, 257, 258`** | SPI `224..226` | **CPU2** | Level | `0x064973AF..3B7` | `0x064C0BF2, C50, C28` | **DMP SMAPH-H GPU (`0x7C168000`)**: Render Done / Surf Clear / 2D BitBLT |
| **`273..275, 277..280`** | SPI `241..248` | CPU0 | Edge | `0x064973D7..3F1` | `0x06663050` | **7× UHS-II / SDMA / High-Speed Serial Engine IRQs** (`0x08E215EC`; SPI 244 / INTID 276 unused) |
| **`282..286`** | SPI `250..254` | CPU0 | Level | `0x064973F7..40F` | `0x06499734(0..4)` | **5× I²C Controllers (`0x7F058000..0x7F058400`)** (`arm_i2c.c`) |
| **`294, 295`** | SPI `262, 263` | CPU0 | Level | `0x06497423, 429` | `0x0648F51C(2, 3)` | **PL011 UART2 (`0x7F052000`, `usbcharge` MCU) & UART3 (`0x7F053000`, Hotshoe/XLR)** |
| **`298, 299`** | SPI `266, 267` | CPU0 | Edge | `0x06497433, 437` | `0x064A8570, 578` | **System Watchdog / Core Monitor** (touches GICC / signals `0x065968D4`) |
| **`320..329`** | SPI `288..297` | CPU0 | Edge | `0x06497463..4BF` | `prog` + `pb3:0x0789106A..142` | **Video Codec Core 0 (`0x7C060000`) & Core 1 (`0x7C070000`)** (H.264/HEVC) |
| **`330, 331`** | SPI `298, 299` | CPU0 | Edge | `0x064974CF, 4D3` | `pb3:0x078911BE, 1DA` | **CDU / JPU Hardware JPEG Codec (`0x7C156000`)** |
| **`332..343`** | SPI `300..311` | CPU0 | Edge | `0x064974D7..503` | `pb3:0x07891274..2EE` | **VCL / Video Encoder Sub-block IRQs** (`postboot3`) |
| **`400..407`** | SPI `368..375` | CPU0 (`402`: **CPU1**) | Level | `0x0649758B..6B9` | `0x0649758A..6B8` | **GPIO EXTI Bank 0 (`0x7F085000 + 4*i`)**: `402`→CPU1 (`0x0652E7F0`), `404`→`0x0681D526`, `405`→`0x0675A3DA`, `406/407`→Dial Encoders (`0x06543A84/A74`) |
| **`408..415`** | SPI `376..383` | CPU0 | Level | `0x064976F9..847` | `0x064976F8..846` | **GPIO EXTI Bank 1 (`0x7F086000 + 4*i`)**: `409/413/415`→Dial Encoders (`0x06543A5E/A94`), **`410..412`→MSHUT Curtain Photo-Interrupters** (`0x0657AA3E/AB8/B30`), **`414`→I²C `0x38` Touch/Sensor IRQ** (`0x0671D4D4`) |
| **`416..423`** | SPI `384..391` | CPU0 | Level | `0x06497887..9E3` | `0x06497886..9E2` | **GPIO EXTI Bank 2 (`0x7F087000 + 4*i`)**: `416`→`0x0675A3D0`, `417`→`0x06517F22`, `418/422`→Dial Encoders (`0x06543A5E/A48`) |

---

## 3. Exhaustive SoC MMIO Peripheral Aperture Map

Scanned across `.text` literal pools (`T16 LDR`, `T32 LDR.W`, `ARM LDR`, `MOVW+MOVT`, `MOV.W #imm`) and `.rodata`/`.data` base tables of all 10 firmware binaries (`loader1`, `loader2`, `image3`, `loader3`, `dram_sleep`, `zboot`, `program`, `postboot1`, `postboot3`, `postboot5`) `[反汇编]`.

### 3.1 `0x40000000..0x6FFFFFFF` Region Audit `[反汇编]`

- **Zero hardware MMIO blocks exist in `0x40000000..0x6FFFFFFF`.**
- Verified 256 B-aligned code literals (`0x40A00000`, `0x40DA0000..0x40E00000`, `0x41980000`, `0x437F0000`) are **software-only NAND FTL Storage Virtual Addresses**: `SVA = 0x40000000 + (flash_addr - 0x01240000)` (`[0x40000000, 0x46AC0000)`), consumed by `0x06809784` without CPU dereference.
- `0x5700B500` / `0x5B00B500` in `postboot1` are GUI/graphics bitmask/color constants, not MMIO.

### 3.2 Complete `0x70000000..0x7FFFFFFF` Hardware Block Map `[反汇编][DTB]`

| Base Aperture | Size / Sub-blocks | Refs (Binaries) | Hardware Block Identification & Key Registers |
| :--- | :--- | :--- | :--- |
| **`0x70001000`** | `0x1B000` (4 cores × `0x8000`) | 43 (all) | **ARM GIC-400 Distributor (`+0x1000`) & CPU IF (`+0x2000`)** |
| **`0x70021000`** | `4 KiB` (16-bit regs) | 69 (`l1/l2/l3/prog`) | **Custom Parallel NAND Controller** (`+0x04` cmd, `+0x1C` 16-bit FIFO, `+0x22` R/B#, `+0x40/42` ctrl/err, `+0x6C` cap; polled, no IRQ) |
| **`0x70028000`** | `16 KiB` (`..0x7002BFFF`) | 92 (`l1/l2/l3/ds/prog`) | **Always-On (AON) On-Chip SRAM**: `loader2` hdr (`0x70028000`), `dram_sleep` (`0x70028000`, 6 KiB), SMP mailboxes (`0x70029CE0..CF3`), warm-boot flag (`0x70029CF4`), `loader1` trampoline (`0x70029D00`), boot stack (`0x7002BFF0`) |
| **`0x7B000000`** | `192 KiB` (`..0x7B02FFFF`) | 4 (`prog`) | **`0x7B` Dual-Core DSP — Core #0 (5-Axis IBIS / Gyro / High-Res Shift Servo)**: 128 KiB DMEM (`0x7B000000 ← 0x06A3D918`, mailbox `0x7B004000..18`, INTID `182` on CPU1, owns `SPI2 0x7F042000`) + 64 KiB PMEM (`0x7B020000 ← 0x06A2D918`) |
| **`0x7B040000`** | `192 KiB` (`..0x7B06FFFF`) | 19 (`prog`) | **`0x7B` Dual-Core DSP — Core #1 (L-Mount Lens High-Speed Bus `"LDAFR"`)**: 64 KiB DMEM (`0x7B040000 ← 0x06A6D918`, mailbox `0x7B044000/4200`, INTIDs `183/185`) + 64 KiB PMEM (`0x7B060000 ← 0x06A5D918`) |
| **`0x7B100000`** | `256 KiB` (`..0x7B13FFFF`) | 54 (`l2/prog/pb3`) | **CEVA-XM4 256 KiB DMEM** (loaded from `hr_d_prog.bin` / `hm_d_prog.bin`; reused during early cold boot as `loader2` 32 KiB execution SRAM `0x7B100000..8C5C`) |
| **`0x7B140000`** | `64 KiB` (`..0x7B14FFFF`) | 4 (`prog/pb3`) | **CEVA-XM4 64 KiB PMEM** (loaded from `hr_c_prog.bin` / `hm_c_prog.bin` @ `0x065BA694..B8`) |
| **`0x7B190000`** | `64 KiB` (`2xxx..Fxxx`) | **472** (`prog/l2`) | **Sony IMX410 Sensor / SLVS-EC Timing / Shutter Sync Hub**:<br/>• `0x7B192000/2804/2C00` (18 refs, `0x0659562A`)<br/>• **`0x7B193400..4B`** (25 refs, `0x067091F2` **Sony IMX410 CMOS Sensor Serial Bus**, see §7.4)<br/>• `0x7B194000..427C` (33 refs, `0x0653E264`)<br/>• **`0x7B196000..6FFF`** (176 refs, `0x7B196974/69A0` INTID 213, `0x7B196C00/C70/D84` MSHUT/Sensor/USB sync `0x06579A18`)<br/>• `0x7B197000..7FFF` (82 refs), `0x7B198000..9FFF` (36 refs), `0x7B19A000..AFFF` (60 refs, `0x0676A844`), `0x7B19B000/D000/E000/F000` (38 refs) |
| **`0x7C000000`** | `64 KiB` (`0xxx,8xxx,Axxx,Cxxx,Exxx,Fxxx`) | **370** (`prog`) | **ISP Frontend / Image Pipe Core**: `0x7C000000/11C/134/410` (64 refs), `0x7C008000/A000` (32 refs, `0x063C8F20`), `0x7C00C000..CFFF` (74 refs, RAW DMA & HW `.RW2` lossless compressor), `0x7C00E000..EFFF` (138 refs, OB/WB/LSC/DPC), `0x7C00F000..FFFF` (62 refs; `0x7C00FE60` IRQ block for INTID `236..249`) |
| **`0x7C015000`** | `4 KiB` (`0x7C015000..52FF`) | **201** (`all`) | **PMU / Reset / Clock / PLL & AON Context Controller**: `0x7C015000/04/10/38/74/88` (clocks/resets), `0x7C0151D8` (`dram_sleep` mask), `0x7C0151F0` (hard reset trigger), `0x7C0151F4..5200` (Fault DFSR/CPU/PC latch & 4-word AON sleep context; `0x7C0151FC` load bitmap), `0x7C015210/240/250` (DDR handshake/PLL) |
| **`0x7C01F000`** | `4 KiB` (`0x7C01F000..F0FF`) | 44 (`l2/prog`) | **CEVA-XM4 DSP Control / Job Submission MMIO** (`0x7C01F070` = job descriptor PA, driver vtable `0x08AA7EFC`, `0x067C14B6..1628`; see `LENS_AF_MOTOR_AND_XM4_BOXES.md` §4) |
| **`0x7C050000`** | `44 KiB` (`0xxx..Axxx`) | **145** (`prog/pb1/pb3`) | **AVIO Display Engine**:<br/>• `0x7C050000..1FFF` Pipe 0 (`0x7C050C10/DB0/EF0`, commit `0x7C051C00/C98`, INTID 252)<br/>• `0x7C052000..3FFF` Pipe 1 (`0x7C052C10/DB0/EF0`, INTID 253)<br/>• `0x7C054000..5FFF` Mixer / Timing (`0x7C054C4C/E60`, INTID 228)<br/>• `0x7C056000..6FFF` Display Scaler/OSD (`0x7C056400/4F0/600`, 36 refs)<br/>• **`0x7C057000..7FFF` HDMI TX / CEC Core** (`0x7C057000`, `0x7C057810/14/1C`, INTID `254/255`, 23 refs)<br/>• `0x7C058000/A000` Output Interfaces (8 refs) |
| **`0x7C060000`** | `48 KiB` (`0000/4000/8000`) | 138 (`prog/pb3`) | **Video Codec Engine Core 0** (H.264 / HEVC Main10, INTID `145, 320..323`) |
| **`0x7C070000`** | `48 KiB` (`0000/4000/8000`) | 138 (`prog/pb3`) | **Video Codec Engine Core 1** (mirror of Core 0, INTID `148, 324..329`) |
| **`0x7C080000`** | `48 KiB` (`0000/4000/8000`) | 92 (`prog`) | **Image Processing / NR / Resizer Accelerator #0** *(newly mapped)* (`0x065482AA`) |
| **`0x7C098000`** | `32 KiB` (`0x7C090000/8000`) | 22 (`prog`) | **Image Processing / NR / Resizer Accelerator #1** *(newly mapped)* (`0x06548242`) |
| **`0x7C0A0000`** | `52 KiB` (`0xxx..Cxxx`) | **202** (`pb3` only!) | **VCL Video Bitstream / Entropy / Rate-Control Hardware** *(newly mapped)* (`0x7C0A1000/28A0/34A0/41EC/8800/9000/C000`, exclusively driven by `postboot3` `VclVideoEncodeManager`) |
| **`0x7C100000`** | `4 KiB` (`0x7C100AB0/ABC`) | 5 (`prog`) | **USB 3.0 SoC Glue / PHY Wrapper** (`panasonic,pvc03v-dwc3` node name in DTB) |
| **`0x7C140000`** | `4 KiB` | **179** (`prog/l2`) | **Audio PCM DMA & Coprocessor Control Hub**:<br/>• `0x7C140400`: System/DMA control (21 refs)<br/>• `0x7C140600..8FF`: Audio PCM DMA ch 0..2 (`0x7C140600/618/844`, INTID 176)<br/>• `0x7C14071C/720/778/794`: `0x7B` Coprocessor Reset/Boot Vector (`0x1000`) & Control |
| **`0x7C148000`** | `4 KiB` (`0x7C148000/04`) | 2 (`l1/l2`) | **Boot / VA0 Window Remap Controller** (switches `0x00000000` vector mapping from BootROM/SRAM to DDR) |
| **`0x7C156000`** | `12 KiB` (`6000..78xx`) | 46 (`pb3` + `prog` tbl) | **CDU / JPU Hardware JPEG Codec** (`0x7C156004` start, `0x7C157078/84` Y/C ptr, `0x7C157808` done, INTID `330/331`) |
| **`0x7C160000`** | `4 KiB` (`0000..014C`) | 19 (`l1/prog`) | **SoC Stage / SMP Core-Release Controller**: `0x7C160000/0C0/0CC` (RTOS stage status/ctrl, tbl `0x06FEFAA0`), `0x7C160140/148` (4-bit secondary CPU GO gate `0xF`) |
| **`0x7C168000`** | `12 KiB` (`..0x7C16AFFF`) | tbl `0x070D58D0` (`prog`) | **DMP SMAPH-H 2D/OpenVG 1.1 / GLES 1.1 GPU** (INTIDs `256/257/258` → CPU2) |
| **`0x7C180000`** | `56 KiB` (`0xxx,1xxx,4xxx,5xxx,8xxx..Dxxx`) | **354** (`prog`) | **ISP Dual-Channel Main Pipeline / 3A / Statistics Engine** *(undocumented)* (`0x7C180000/1000`, `0x7C184000/5000`, `0x7C188000/9000/A000/B000`, `0x7C18C000/D000`) |
| **`0x7C190000`** | `56 KiB` (`0xxx,1xxx,3xxx..6xxx,Dxxx`) | **134** (`prog`) | **ISP Color / Gamma / Lens Shading / Scaler Engine** *(undocumented)* (`0x7C190000..6000`, `0x7C19D000`) |
| **`0x7C200000`** | `448 KiB` (`0x7C20C000..CFFF`) | **120** (`prog/pb5`) | **Synopsys DWC3 USB 3.0 Controller** (DTB `0x7C200000`, size `0x70000`, Global/Device regs at `+0xC100..CFFF`, INTID 151) |
| **`0x7C300000`** | `48 KiB` (`0000/2000/4000/A000`) | 85 + tbls (`prog/pb3/pb5`) | **3× Panasonic SDHCI + UHS-II PHY / Pinmux**:<br/>• `0x7C300000` (8 KiB): SD Slot 1 (`A:\`, INTID 87/88, CPU0)<br/>• `0x7C302000` (8 KiB): SD Slot 2 (`B:\`, INTID 89/90, CPU0)<br/>• `0x7C304000` (8 KiB): SDIO Slot 3 MT6630 Wi-Fi/BT (INTID 91/92, CPU3)<br/>• `0x7C30A000..ACFF` (83 refs): SD/UHS-II PHY, Pinmux (`0x7C30A610/AB44/AB48`) & Card/VBUS Status (`0x7C30AC9C bit18`) |
| **`0x7C3C0000`** | `64 KiB` (`0x7C3C8000/8968/896C`) | `l2/ds` | **LPDDR4 Controller & PHY Channel 0** (offset `+0x188` self-refresh in `dram_sleep`) |
| **`0x7C3E0000`** | `64 KiB` (`0x7C3E8968`) | `l2/ds` | **LPDDR4 Controller & PHY Channel 1** (offset `+0x188` self-refresh in `dram_sleep`) |
| **`0x7F000000`** | `12 KiB` (`0000/1000/2000`) | **168** (`img3/l3/prog/pb3`) | **3× 16-Channel System DMAC (`DMAC0/1/2`, 48 Channels, INTIDs `96..143`)** *(corrected from "IPC ch 0")*: each bank has `+0x002C` 16-bit IRQ status/ack, `+0x040C` channel ctrl, `+0x0D00` descriptor/trigger window (DMAC0 `+0x0D00` used by RTOS NAND sector DMA) |
| **`0x7F020000`** | `52 KiB` (`0000..C020`) | tbls (`l2/img3/l3/prog`) | **13× ARM SP804 Dual Timers (26 Channels, INTIDs `36..61`)** (27 MHz `tim_clk`, custom `Ctrl bit4` auto-pulse IRQ; see §6) |
| **`0x7F030000`** | `12 KiB` (`0000/1000/2000`) | 9 + tbl (`prog`) | **3× Synchronous 16-bit ADC Banks (23 Active Channels)** (see §5) |
| **`0x7F038000`** | `4 KiB` (`0000/02A0/0328`) | 15 (`l2/l3/prog`) | **Peripheral Clock Gate / Reset Controller** *(newly verified)*: `+0x2A0` ADC Bank 1/2 clock/power status (`bit0`/`bit1` checked by `0x0659ED98`), `+0x328` I²C clock/reset (`arm_i2c.c @ 0x06498D30`) |
| **`0x7F039000`** | `4 KiB` (`0000..00AC`) | 15 + tbl `0x070D503C` (`prog`) | **8-Channel Hardware PWM / Actuator Controller** (table `0x06FC38E4`: 8 chs `+0x10..+0x88` & `+0x90..+0xAC`, `+0x08` ch enable mask; drives `MSHUT` MG0/MG1 shutter solenoids @ `0x067B727E` & actuator channels @ `0x065B3820`) *(newly identified)* (`0x065B38E6`, `0x065B799C..7A24`, 16-byte/ch stride at `+0x10..+0xAC`, `use_AADLoop` / `vAUDIO_TestMicStart_in`) |
| **`0x7F040000`** | `28 KiB` (`0000..6000`) | tbls (`l2/prog`) | **7× ARM PL022 SSP/SPI Controllers** (`SPI0..SPI6`, 4 KiB stride; see §7.1) |
| **`0x7F050000`** | `20 KiB` (`0000..4000`) | tbl `0x070D5130` (`prog/dtb`) | **5× ARM PL011 UART Controllers** (`UART0..UART4`, 4 KiB stride, 13.5 MHz `apb_pclk`, INTIDs `85, 86, 294, 295, 296`; see §7.3) |
| **`0x7F058000`** | `1.25 KiB` (`0000..0400`) | tbls `0x06FF1188`, `0x08AB4E00` | **5× Exynos-Style I²C Controllers** (`I2C0..I2C4`, `0x100` stride, INTIDs `282..286`; see §7.2) |
| **`0x7F080000`** | `32 KiB` (`0000..7FFF`) | **363** (`all`) | **GPIO / Pinmux (232 Pads across `0x0000..0x407C`) + 24-ch EXTI (`0x5000/6000/7000`, INTIDs `400..423`)** (see §4) |
| **`0x7F0E0000`** | `36 KiB` (`0000/0494`, `8000/8620/8720`) | 16 (`prog`) | **LCD / EVF Backlight PWM Controller** *(newly identified!)* (`0x06483ABC`, `avio_lcd_bl_enable` / `avio_lcd_pwm_gpio_set_func`) |
| **`0x7F100000`** | `16 KiB` (`0000..3008`) | **78** (`prog`) | **HDMI TX / Display PHY Companion Register Block** *(newly identified)* (`0x06409B88..9B9E`, paired directly with `0x7C05781C` and `0x7F200000`) |
| **`0x7F200000`** | `8 KiB` (`0000..1000`) | 15 (`img3/prog`) | **Display / MIPI-DSI or High-Speed SerDes PHY** *(newly identified)* (`0x06409C32..C8E`, initialized in `image3` and controlled alongside `0x7F100000`) |

---

## 4. GPIO / Pinmux (`0x7F080000..0x7F084FFF`), EXTI (`0x7F085000..0x7F087FFF`) & PMIC GPIO

### 4.1 SoC GPIO Pad Control Register Format (`0x7F080000..0x7F084FFF`) `[反汇编]`

Every SoC pin has its own dedicated 32-bit MMIO register (4-byte stride). `program.bin @ 0x06EE5DE4..0x06EE6524` enumerates **232 GPIO pads** (`{uint32_t reg_addr, uint32_t pin_id}`) across 13 port banks (`0x7F080000, 0400, 0800, 0C00, 1000, 1400, 1800, 1C00, 2000, 2400, 2800, 2C00, 3000`, plus `0x4000/407C` accessed directly).

Decoded from `loader3.bin @ 0x1148..0x11A4` (init writes `0x70014110`, `0x70014010`, `0x70010111`, `0x73010010`, `0x77010010`) and `program.bin` GPIO reads/writes (`0x06544974`, `0x0670B29A`, `0x064839AC`):

| Bit(s) | Access | Function & Verified Evidence |
| :---: | :---: | :--- |
| **`bit 0`** | R/W | **Output Data Level** (`1` = Drive High, `0` = Drive Low; written with bit 28 mask: `0x10000001` = High, `0x10000000` = Low) `[反汇编]` |
| **`bit 4`** | RO | **Input Pin Level** (`ldrh rX, [pad]; ubfx rX, rX, #4, #1` or `lsls rX, #0x1B; bmi` tests bit 4) `[反汇编]` |
| **`bit 8`** | R/W | **Direction / Output Enable** (`0x70010110/0111` vs `0x70010010` / `0x77010010` input pad) `[推测]` |
| **`bits [15:12]`** | R/W | **Pull / Drive Strength / Slew Config** (`0x4000`, `0x6000`, `0x0000` in `loader3`) `[推测]` |
| **`bit 16`** | R/W | **Pad Input Enable / Schmitt** (set in all `loader3` entries `0x7x01xxxx`) `[推测]` |
| **`bits [26:24]`** | R/W | **Pinmux Alternate Function Select (`0..7`)** (`0` = GPIO/Alt0, `3` = `0x7301xxxx`, `4` = `0x7401xxxx`, `5` = `0x7501xxxx`, `7` = `0x7701xxxx` GPIO input) `[反汇编]` |
| **`bits [30:28]`** | WO | **Write-Enable Mask Bits**: `bit 28` (`0x10000000`) enables writing `bit 0` (atomic single-pin output toggle without RMW!); `0x70000000` enables full pad config write in `loader3` `[反汇编]` |

### 4.2 GPIO EXTI Interrupt Controller (`0x7F085000 / 6000 / 7000`) `[反汇编]`

- **3 Banks × 8 Channels = 24 External Interrupts** (4-byte stride per channel):
  - Bank 0: `0x7F085000 + 4*i` (`i=0..7`) → **GIC INTID `400..407`** (note: `402` routes to CPU1!)
  - Bank 1: `0x7F086000 + 4*i` (`i=0..7`) → **GIC INTID `408..415`**
  - Bank 2: `0x7F087000 + 4*i` (`i=0..7`) → **GIC INTID `416..423`**
- **Register Semantics** (from `0x0649758A..0x064979FE` & `0x06544722..0x0654481E`):
  - **IRQ Ack / Clear**: RMW `reg |= 0x3000` (bits 12..13) on lower 16 bits (`bfi r0, r1, #0, #16`).
  - **Edge / Enable Config**: bits `[5:4]` (`0x30` = both edges/enable; `bic #0x10; orr #0x20` = falling/single edge).

### 4.3 23-Entry Key Matrix Initializer (`RAM 0x08AA89E4` ← `ROM 0x070C939C`) `[反汇编]`

The `.data` scatter-loader copies `0x070879B8..0x070DC95C` → `0x08A67000`. Thus `RAM 0x08AA89E4` is initialized directly from **`program.bin` VA `0x070C939C` (file offset `0xE4939C`)**, containing **23 entries** (`{uint32_t raw0_mask, uint32_t cooked_code}`) for main body buttons (`raw0 @ 0x08E20F74`), immediately followed at `RAM 0x08AA8A9C` (`ROM 0x070C9454`) by **14 entries** for AF Joystick & Grip controls (`raw2 @ 0x08E20F7C`):

| # | `raw0` Bitmask | `cooked` Code | Key Name (`0x06F1003C`) | Hardware Source, Exact Register / ADC Channel & Polarity (`0x06544974`) |
| :-: | :--- | :--- | :--- | :--- |
| 0 | `0x00000001` | `0x00000100` | `KEY_SHUTTER_HALF` | **SoC GPIO `0x7F08103C` bit 4 ACTIVE-HIGH** (OR Grip `0x0654798C`) |
| 1 | `0x00000002` | `0x00000200` | `KEY_SHUTTER_FULL` | **SoC GPIO `0x7F081038` bit 4 ACTIVE-LOW** (OR Grip `0x0654799A`) |
| 2 | `0x00000004` | `0x00000004` | `KEY_UP` | **ADC Bank 2 ch 0** (`0x7F032014`, RAM `0x08E21156`): `184 ± 56` (`0x063191AE`) |
| 3 | `0x00000008` | `0x00000008` | `KEY_DOWN` | **ADC Bank 2 ch 0** (`0x7F032014`, RAM `0x08E21156`): `602 ± 56` (`0x063191B2`) |
| 4 | `0x00000010` | `0x00000002` | `KEY_RIGHT` | **ADC Bank 2 ch 0** (`0x7F032014`, RAM `0x08E21156`): `387 ± 56` (`0x063191B0`) |
| 5 | `0x00000020` | `0x00000001` | `KEY_LEFT` | **ADC Bank 2 ch 0** (`0x7F032014`, RAM `0x08E21156`): `0..56` (`< 0x39`) |
| 6 | `0x00000040` | `0x00000800` | `KEY_MOVIE` (REC) | **PMIC SPI3 reg `0x44C/44E`** (RAM `0x08AA0974+2` **bit 12 ACTIVE-LOW**) |
| 7 | `0x00000080` | `0x01000000` | `KEY_ISO` | **SoC GPIO `0x7F08101C` bit 4 ACTIVE-LOW** (`0x06544A52`) |
| 8 | `0x00000100` | `0x00800000` | `KEY_WB` | **SoC GPIO `0x7F081018` bit 4 ACTIVE-LOW** (`0x06544A5E`) |
| 9 | `0x00000200` | `0x02000000` | `KEY_EXPOSE` (`+/-`) | **PMIC SPI3 reg `0x44C/44E`** (RAM `0x08AA0974+2` **bit 13 ACTIVE-LOW**) |
| 10 | `0x00000400` | `0x00000020` | `KEY_PLAY` | **SoC GPIO `0x7F080050` bit 4 ACTIVE-LOW** (`0x06544BEE`) |
| 11 | `0x00000800` | `0x00004000` | `KEY_Q_MENU` | **SoC GPIO `0x7F08106C` bit 4 ACTIVE-LOW** (`0x06544BDC`) |
| 12 | `0x00001000` | `0x00200000` | `KEY_LVF` (EVF/LCD) | **ADC Bank 1 ch 1** (`0x7F031018`, RAM `0x08E2114A`): `0..56` (`0x06544A8C`) |
| 13 | `0x00002000` | `0x00000400` | `KEY_AF_ON` | **SoC GPIO `0x7F080420` bit 4 ACTIVE-LOW** (`0x06545544` / `0x06544940`) |
| 14 | `0x00004000` | `0x00002000` | `KEY_AF_MODE` | **ADC Bank 1 ch 1** (`0x7F031018`, RAM `0x08E2114A`): `0x06544A9A` (`<= 525`) |
| 15 | `0x00008000` | `0x00000010` | `KEY_CENTER` (`MENU/SET`) | **SoC GPIO `0x7F082814` bit 4 ACTIVE-LOW** (`0x06545536`) |
| 16 | `0x00010000` | `0x00000080` | `KEY_DELETE` (BACK) | **ADC Bank 1 ch 6** (`0x7F03102C`, RAM `0x08E21154`): `>= 682` (`0x2AA`) |
| 17 | `0x00020000` | `0x00000040` | `KEY_DISPLAY` (DISP) | **ADC Bank 1 ch 6** (`0x7F03102C`, RAM `0x08E21154`): `<= 341` (`0x155`) |
| 18 | `0x00040000` | `0x00010000` | `KEY_FN_AUX` | Grip / Sub-MCU helper (`0x065446C0`) |
| 19 | `0x00080000` | `0x00100000` | `KEY_FUNCTION_1` | **SoC GPIO `0x7F082C3C` bit 4 ACTIVE-LOW** (`0x06544AA8`) |
| 20..22 | `0x00100000..400000` | `0x400 / 0x10000 / 0x20000` | Grip `AF-ON` / `Fn` | Battery Grip (`DMW-BGS5`) & `0x06544B3E` (`0x06735490`) |

### 4.4 Master SoC GPIO Signal Directory (`0x7F08xxxx`) `[反汇编]`

| Register VA | Bit / Mask | Dir & Polarity | Verified Signal Name & Function | Driver Evidence |
| :--- | :--- | :---: | :--- | :--- |
| **`0x7F080028`** | `bit 4` (`0x10`) | IN, Active-Low | **SD Slot 2 (`B:\`) Write-Protect (`WP`)** | `0x064B20B2` (`lsls #0x1B; bmi -> 0`) |
| **`0x7F08002C`** | `bit 4` (`0x10`) | IN | **Rotary Dial Quadrature Phase A** (paired w/ `0x7F081070`, INTID 409) | `0x06497744` → `0x06543A5E` |
| **`0x7F080030`** | `bit 4` (`0x10`) | IN | **Rotary Dial Quadrature Phase B** (paired w/ `0x7F081054`, INTID 422) | `0x064979D2` → `0x06543A48` |
| **`0x7F08004C`** | `bit 4` (`0x10`) | IN | **Body Mechanical Switch (Operation Lock Lever; 注：实机证实 DC-S5 电池仓盖与 SD 仓盖均无传感器)** → `pkt+0x14` | `0x06544C3C` → `0x0654544A` |
| **`0x7F080050`** | `bit 4` (`0x10`) | IN, Active-Low | **`PLAY` Button** (also read in `loader2`!) | `0x06544BEE`, `loader2+0x5B84` |
| **`0x7F08005C`** | `bit 4` (`0x10`) | IN | **System / PMIC Status Input** | `0x0642BF34`, `0x06753192` |
| **`0x7F080064`** | RMW | OUT/PWM | **LCD Backlight PWM Pinmux/Control** | `0x064839DA` (`avio_lcd_pwm_gpio_set_func`) |
| **`0x7F080068`** | `bit 4` (`0x10`) | IN | **Grip / Accessory Detect** (`0x08AEF064`) | `0x065478C0` |
| **`0x7F080094`** | `bit 4` (`0x10`) | IN, Active-Low | **SD Slot 2 (`B:\`) Card Detect (`CD#`)** (11-sample debounce) | `0x064B205E` |
| **`0x7F080408`** | `bit 4` (`0x10`) | IN, Active-Low | **Vari-Angle Flip LCD Hall Sensor #1 (Open/Closed)** (50-tick debounce → `pkt+0x22`) | `0x06544ECA`, `0x06735498` |
| **`0x7F08040C`** | `bit 4` (`0x10`) | IN, Active-Low | **Vari-Angle Flip LCD Hall Sensor #2 (180° Flipped)** (20-tick debounce → `pkt+0x23`) | `0x06544EE2`, `0x067354A8` |
| **`0x7F080410`** | `bit 4` (`0x10`) | IN, Active-Low | **SD Slot 1 (`A:\`) Card Detect (`CD#`)** (11-sample debounce) | `0x064B2030`, `0x06426EBE` |
| **`0x7F080414`** | `bit 4` (`0x10`) | IN, Active-Low | **SD Slot 1 (`A:\`) Write-Protect (`WP`)** | `0x064B20A4` |
| **`0x7F080420`** | `bit 4` (`0x10`) | IN, Active-Low | **`AF-ON` Button** | `0x06545544`, `0x06544940` |
| **`0x7F08081C`** | OUT | OUT | **LCD Power / Lens / System Control** (9 refs) | `0x0647EA56`, `0x06759418` |
| **`0x7F080C2C, 30, 34`** | `bit 4` each | IN (3-bit) | **AF-S / AF-C / MF 3-Position Focus Mode Lever** (`0bxyz` → TBB `1/2/3` → `pkt+0x1B`) | `0x06544C86..CE6` |
| **`0x7F081000`** | `bit 4` (`0x10`) | IN, Active-Low | **Main Power Switch (ON/OFF Lever)** (also read in `loader2`) | `0x064232B8`, `0x0644E032`, `loader2+0x3F0` |
| **`0x7F081018`** | `bit 4` (`0x10`) | IN, Active-Low | **`WB` Button** (`raw0 0x100`) | `0x06544A5E` |
| **`0x7F08101C`** | `bit 4` (`0x10`) | IN, Active-Low | **`ISO` Button** (`raw0 0x80`) | `0x06544A52` |
| **`0x7F081038`** | `bit 4` (`0x10`) | IN, Active-Low | **`SHUTTER_FULL` (2nd Release)** (`raw0 0x2`) | `0x06544BAC` |
| **`0x7F08103C`** | `bit 4` (`0x10`) | IN, **Active-High** | **`SHUTTER_HALF` (1st Release)** (`raw0 0x1`) | `0x06544B86` |
| **`0x7F081054`** | `bit 4` (`0x10`) | IN | **Rotary Dial Phase A** (INTID 422) | `0x064979C8` |
| **`0x7F08106C`** | `bit 4` (`0x10`) | IN, Active-Low | **`Q_MENU` Button** (`raw0 0x800`) | `0x06544BD8` |
| **`0x7F081070`** | `bit 4` (`0x10`) | IN | **Rotary Dial Phase B** (INTID 409 / 418) | `0x06497746`, `0x064978FE` |
| **`0x7F081C04`** | OUT | OUT | **L-Mount Lens / Motor Control** (12 refs, INTID 402 `0x0652E7F0`) | `0x0652E7B4..8C6` |
| **`0x7F081C0C`** | `0x10000001/0` | OUT, Active-High | **SPI3 Chip Select (RTC + PMIC + Audio Codec ASIC)** | `0x0670B29A`, `0x0647BF3A`, `loader2+0x3FC` |
| **`0x7F081C14`** | `0x10000001/0` | OUT | **Headphone Amp (`I2C0 0x30`) Hardware Reset** | `0x064A0730`, `0x064A09C6` |
| **`0x7F081C18`** | `0x10000001/0` | OUT | **LCD Backlight Enable** (`avio_lcd_bl_enable`) | `0x064839AC` |
| **`0x7F081C20`** | OUT | OUT | **EVF / LCD Power & Reset** (`avio_evf_driver_hardreset`) | `0x0647DE8C`, `0x06483D42` |
| **`0x7F081C50`** | `bit 4` (`0x10`) | IN | **Rotary Dial / EXTI4..6 Input** | `0x064976A2`, `0x06543B2E` |
| **`0x7F081C58`** | `0x10000001/0` | OUT | **`0x7B` Coproc #0 Sync / Flash Trigger Out** (driven by INTID 182 on CPU1) | `0x06637454`, `0x065696D8` |
| **`0x7F082400..58`** | Pinmux | OUT | **LCD / EVF Parallel RGB Data & Sync Bus** (table `0x06E39580`) | `0x064855D4`, `0x06E39580` |
| **`0x7F08280C / 10`** | OUT/IN | OUT/IN | **EVF / Touch / Sensor Reset & IRQ** (paired w/ EXTI `0x7F085010`) | `0x0681CDE8..D526` |
| **`0x7F082814`** | `bit 4` (`0x10`) | IN, Active-Low | **`MENU/SET` (`KEY_CENTER`) Button** (`raw0 0x8000`) | `0x06545536` |
| **`0x7F082818`** | OUT | OUT | **EVF / LCD Hard Reset** | `0x0647DE82`, `0x06484DC0` |
| **`0x7F08281C`** | `bit 4` (`0x10`) | IN | **Rotary Dial Input** (INTID 407) | `0x064976E2`, `0x06543B52` |
| **`0x7F082C3C`** | `bit 4` (`0x10`) | IN, Active-Low | **`Fn1` Button** (`raw0 0x80000`) | `0x06544AA8` |
| **`0x7F082C40 / 301C`** | OUT | OUT | **EVF Driver & EVF TX Hard Reset** (`avio_evf_tx_driver_hardreset`) | `0x06483CB8`, `0x06483CD4` |
| **`0x7C30AC9C`** | `bit 18` | IN | **Accessory / Card / VBUS Detect** (non-`0x7F08` pin in SD/PHY block! → `pkt+0x10`) | `0x06544D48` (`lsls #0xD; bpl`) |

### 4.5 PMIC / Sub-MCU GPIO & LED Controller (SPI3 `0x7F043000`, CS `0x7F081C0C`) `[反汇编]`

- **PMIC GPIO Output API `0x06549C14(uint32_t mask, int level)`** (32-bit shadow @ `0x08AA6E04`, protected by lock `#0x11`):
  - `mask <= 0x80` → SPI3 reg **`0x448`**; `<= 0x8000` → **`0x44A`**; `<= 0x800000` → **`0x44C`**; `<= 0x40000000` → **`0x44E`** (`mask = 0xFFFFFFFF` returns current shadow).
  - **Verified Bit Assignments**:
    - `0x00000001, 0x00000002, 0x00000010, 0x00000020` (`reg 0x448` bits 0,1,4,5): **Hotshoe / DMW-XLR1 Audio Power & Routing** (`XLR_Task @ 0x0651D28E..2C8`)
    - `0x00000040` (`reg 0x448` bit 6) & `0x00800000` (`reg 0x44C` bit 7): **Hotshoe / Flash / Lens Power Rails** (`0x064CB9B6..0x064D22C6`)
    - `0x00000080` (`reg 0x448` bit 7) & `0x00100000` (`reg 0x44C` bit 4): **Headphone Amp Power / Mute Rails** (`audio_hpamp_drc_set @ 0x064A0482..98E`)
    - `0x00002000` (`reg 0x44A` bit 5): **EVF OLED Power Rail** (`avio_evf_driver_powerctl_on @ 0x06483D5C`)
    - `0x00080000` (`reg 0x44C` bit 3): **System Power Rail** (`0x0642C15C`)
- **PMIC GPIO Input Polling `0x06549DF8`** reads SPI3 regs `0x448, 0x44A, 0x44C, 0x44E` → RAM **`0x08AA0974`**:
  - `0x08AA0974+2` bit 8 (active-low): **System/Battery/Hotshoe Switch** (`0x06544D16` → `pkt+0x16`)
  - `0x08AA0974+2` bit 12 (active-low): **`MOVIE/REC` Button** (`raw0 0x40`)
  - `0x08AA0974+2` bit 13 (active-low): **`EXPOSE (+/-)` Button** (`raw0 0x200`)
  - `0x08AA0974+0` bits `[3:2]`: **2-bit Mode / Accessory Status** (`0x06544DD8`)
- **PMIC 4-Channel LED / PWM Driver `0x06549CB0(ch=0..3, mode, val)`**: writes SPI3 regs **`0x602, 0x604, 0x606, 0x608`** (4 LED/PWM channels: Power/Card/Wi-Fi/Self-Timer) + global enable reg **`0x600`** (`0` or `1`)!
- **PMIC 3-Channel Auxiliary ADC `0x06549E7C`**: reads 6 bytes from SPI3 regs **`0x478/47A`, `0x47C/47E`, `0x474/476`**, byte-swaps (`rev16`) into `0x08AA6DFC + {2, 4, 6}` (read via `0x06549E68`)!

---

## 5. Synchronous 3-Bank ADC (`0x7F030000 / 1000 / 2000`) & Calibration Thresholds

### 5.1 Hardware Register Interface (`0x0659ED98`) `[反汇编]`

- **API**: `int adc_read(uint32_t start_ch, uint32_t count, uint16_t *out_buf)` (`0x0659ED98`, protected by RTOS semaphore `#0x19`).
- **3 Hardware Banks** (max channel counts table @ `0x06F48DC4 = {12, 7, 4}`, register pointer table @ RAM `0x08AA7DE8` / ROM `0x070C87A0`):
  - **Bank 0 (`0x7F030000`)**: Logical ch **`0..11`** (12 ch, always powered; logical `12..19` unpopulated).
  - **Bank 1 (`0x7F031000`)**: Logical ch **`20..26`** (`0x14..0x1A`, 7 ch; gated by `0x7F0382A0 bit 0 == 0`).
  - **Bank 2 (`0x7F032000`)**: Logical ch **`27..30`** (`0x1B..0x1E`, 4 ch; gated by `0x7F0382A0 bit 1 == 0`).
- **Register Layout (per bank)**:
  - `+0x00` (`CTRL`): `bit 0` = Start conversion (write `1`, auto-clears on done); `bit 1` = Busy check before start.
  - `+0x04` (`MODE`): Written `0` (single-scan synchronous mode).
  - `+0x08` (`COUNT`): Number of channels to scan (`count`).
  - `+0x0C` (`CH_MASK`): 16-bit channel enable bitmask.
  - `+0x14 + 4*ch` (`DATA[ch]`): Raw 10-bit/16-bit unsigned ADC conversion result (max `0x03FF = 1023`).
  - `+0x58` (`STATUS`): `bit 0 == 1` while conversion busy (`0x0659EEC4` polls both `+0x00 bit 0 == 0` AND `+0x58 bit 0 == 0`, timeout `1000` loops).

### 5.2 Complete 23-Channel ADC Map (RAM Cache `0x08E21130`, Shadow `0x08C9A3F8`) `[反汇编][真机转储]`

`0x06544974` polls all 3 banks every scan tick: Bank 0 (`ch 0..11` → `0x08E21130..46`), Bank 1 (`ch 20..26` → `0x08E21148..54` via `0x065455A6`), Bank 2 (`ch 27..30` → `0x08E21156..5C`).

| Bank | Bank Ch | Logical Ch | MMIO Data Reg | RAM `0x08E21130+` | Signal / Function & Verified Thresholds |
| :-: | :-: | :-: | :--- | :--- | :--- |
| **0** | 0 | `0` | `0x7F030014` | `+0x00` (`..1130`) | Bank 0 ch 0 (polled in bulk `0..11`) |
| **0** | 1 | `1` | `0x7F030018` | `+0x02` (`..1132`) | **Left Shoulder Drive Mode Dial** (`0x06544D30 -> 0x065439EA`, thresholds `0x06319178..7E`: Self-Timer `0..0x38`→`3`, Time-Lapse `~156 (0x9C)`→`4`, Burst II `~317 (0x13D)`→`7`, Burst I `~490 (0x1EA)`→`0`, Single `~672 (0x2A0)`→`2`) |
| **0** | 2 | `2` | `0x7F03001C` | `+0x04` (`..1134`) | Bank 0 ch 2 |
| **0** | 3 | `3` | `0x7F030020` | `+0x06` (`..1136`) | Overwritten by `0x064493AA()` in `0x065455B8` (battery/aux telemetry) |
| **0** | 4 | `4` | `0x7F030024` | `+0x08` (`..1138`) | Bank 0 ch 4 |
| **0** | 5 | `5` | `0x7F030028` | `+0x0A` (`..113A`) | **AF Joystick / Grip Resistor Ladder** (`0x06544AD4 -> 0x065454D8`, thresholds `0x063191AE..B4`: `0`, `184`, `387`, `602`, `802`) |
| **0** | 6 | `6` | `0x7F03002C` | `+0x0C` (`..113C`) | Bank 0 ch 6 |
| **0** | 7 | `7` | `0x7F030030` | `+0x0E` (`..113E`) | **Battery Grip (`DMW-BGS5`) ID / Thermistor** (also polled directly at `0x0653EE72`, `0x06735450`, `0x06449668`) |
| **0** | 8 | `8` | `0x7F030034` | `+0x10` (`..1140`) | **Battery Grip (`DMW-BGS5`) Battery Voltage** (polled at `0x0653EE48`, compared with Main Battery ch 11 at `0x0653EE98`) |
| **0** | 9 | `9` | `0x7F030038` | `+0x12` (`..1142`) | **Grip / Body Analog Input** (`0x065449FE -> 0x06547882`) |
| **0** | 10 | `10` | `0x7F03003C` | `+0x14` (`..1144`) | Bank 0 ch 10 |
| **0** | 11 | `11` | `0x7F030040` | `+0x16` (`..1146`) | **Main Body Battery Voltage** (polled directly at `0x0653EE8C`, `0x06831DD8`; threshold table `0x06319100..40`: Full `> 0x35E (862)`, Mid `0x321 (801)`, Low `0x266 (614)`, Critical Shutdown `< 0x255 (597)` → `0x066C1486(4)`) |
| **1** | 0 | `20` | `0x7F031014` | `+0x18` (`..1148`) | Bank 1 ch 0 (polled `0x065455B0`) |
| **1** | 1 | `21` | `0x7F031018` | `+0x1A` (`..114A`) | **Rear Buttons Ladder (`LVF` + `AF_MODE`)**: `0..56` = `LVF` (`raw0 0x1000`), mid-band = `AF_MODE` (`raw0 0x4000`) (`0x06544A84..AA4`) |
| **1** | 2 | `22` | `0x7F03101C` | `+0x1C` (`..114C`) | **Thermistor / Sensor #1** (`0x06544DD0` → `pkt+0x28`) |
| **1** | 3 | `23` | `0x7F031020` | `+0x1E` (`..114E`) | Bank 1 ch 3 |
| **1** | 4 | `24` | `0x7F031024` | `+0x20` (`..1150`) | **Right Top Mode Dial (`iA/P/A/S/M/M-Movie/S&Q/C1/C2/C3`)** (`0x06544A02 -> 0x06547882`) |
| **1** | 5 | `25` | `0x7F031028` | `+0x22` (`..1152`) | **Thermistor / Sensor #2** (`0x06544DD4` → `pkt+0x2A`) |
| **1** | 6 | `26` | `0x7F03102C` | `+0x24` (`..1154`) | **3-Pos Ladder `DISP` / `DELETE(BACK)`**: `<= 341 (0x155)` = `DISP` (`raw0 0x20000`), `~512` = idle, `>= 682 (0x2AA)` = `DELETE/BACK` (`raw0 0x10000`) (`0x0654492C`) |
| **2** | 0 | `27` | `0x7F032014` | `+0x26` (`..1156`) | **Rear 4-Way D-Pad Ladder** (`0x06545554`, `0x063191AE..B2`): `0..56` = `LEFT`, `184±56` = `UP`, `387±56` = `RIGHT`, `602±56` = `DOWN` |
| **2** | 1 | `28` | `0x7F032018` | `+0x28` (`..1158`) | Bank 2 ch 1 |
| **2** | 2 | `29` | `0x7F03201C` | `+0x2A` (`..115A`) | Bank 2 ch 2 |
| **2** | 3 | `30` | `0x7F032020` | `+0x2C` (`..115C`) | **8-Sample Moving-Average Auxiliary Battery / Temp Channel** (averaged into `0x08AA7DDC` at `0x065449A2..9FC`) |

---

## 6. SP804 Dual Timers (`0x7F020000..0x7F02C020`, 13 Pairs / 26 Channels)

### 6.1 Hardware Architecture & Custom Auto-Pulse Mode `[反汇编][DTB]`

- **Address Tables**: Identical 26-entry base tables appear in `loader2.bin` (`0x0D6C` & `0x5B94`), `loader3.bin` (`0x6FF8`), and `program.bin` at **`0x06EE6734`** (used by `0x0644D958` raw timer value read), **`0x06FF2A50`** (used by main driver `0x06554C20..DF8`, with logical→physical identity map at `0x06FF2B20`), and **`0x070D507C`** (`RAM 0x08AB46C4`).
- **Channel Base Formula**: `base(ch) = 0x7F020000 + (ch >> 1) * 0x1000 + (ch & 1) * 0x20`, `GIC INTID = 36 + ch` (`SPI = 4 + ch`).
- **Input Clock**: **`27.000 MHz`** (`tim_clk = 0x019BFCC0` in DTB; verified by `0x06554DB2` computing `ticks = us * 27 >> prescale_shift`). APB interface clock `apb_pclk = 13.500 MHz` (`0x00CDFE60`).
- **Prescalers (`CONTROL[3:2]`)**: `00` = ÷1 (**27 MHz**), `01` = ÷16 (**1.6875 MHz**, `0.5926 µs/tick`), `10` = ÷256 (**105.46875 kHz**).
- **Panasonic Custom `CONTROL bit 4` (`0x10`)**: `0x06554C7C` unconditionally executes `orr r2, r2, #0x12` (sets 32-bit mode `bit 1` + **`bit 4` auto-pulse IRQ clear**, so edge-triggered GIC INTIDs `36..55, 60..61` fire without ISRs clearing `TimerXIntClr +0x0C`).

### 6.2 Complete 26-Channel SP804 Allocation Table `[反汇编][DTB]`

| Pair | Ch | MMIO Base | INTID (SPI) | CPU | Trig | Clock / Load | Verified Consumer & Driver Callsite |
| :-: | :-: | :--- | :--- | :-: | :-: | :--- | :--- |
| 0 | **0** | `0x7F020000` | `36` (`4`) | CPU0 | Edge | 27 MHz ÷1, `0x6978` (1 ms) | **RTOS System Tick** (`0x06485218`, ISR `0x06485178`) |
| 0 | **1** | `0x7F020020` | `37` (`5`) | CPU0 | Edge | 27 MHz ÷16 (**1.6875 MHz**) | **32-bit Free-Running Monotonic Timestamp Counter** (init in `loader2`, read by `0x0644D958(1)` & delay loop `0x0644DC94`) |
| 1 | **2** | `0x7F021000` | `38` (`6`) | CPU0 | Edge | 27 MHz ÷1, `0x6978` (1 ms) | **1 ms Periodic Subsystem Timer** (`0x0677B70A / 744 / 7A8`, state `0x08F67910`) |
| 1 | **3** | `0x7F021020` | `39` (`7`) | CPU0 | Edge | 27 MHz ÷1, `0x44AA2` | **Audio 48 kHz PCM DMA Page/Stop Timer** (`0x064C03E0`, `281,250 ticks/page`) |
| 2 | **4** | `0x7F022000` | `40` (`8`) | CPU0 | Edge | 27 MHz | **Media / `0x7B` Coprocessor Timeout Timer** (`0x064AB086..29A`) |
| 2 | **5** | `0x7F022020` | `41` (`9`) | CPU0 | Edge | 27 MHz | **Dedicated Serial / Timing Driver** (`0x06708E80`) |
| 3 | **6** | `0x7F023000` | `42` (`10`) | CPU0 | Edge | 27 MHz | **Lens / Mount Comms Timer** (`0x06759584`) |
| 3 | **7** | `0x7F023020` | `43` (`11`) | CPU0 | Edge | 27 MHz ÷1, `0x41EB0` (10 ms) | **10 ms Storage / System Timer** (`0x063BCBB6`) |
| 4 | **8, 9** | `0x7F024000/20` | `44, 45` (`12, 13`) | CPU0 | Edge | 27 MHz | **Display / UI Timing Pair** (`0x0647C9D8 / A08 / A5C`, `0x08BDCCB0`) |
| 5 | **10** | `0x7F025000` | `46` (`14`) | CPU0 | Edge | 27 MHz | Dynamic/Spare (`0x067B7A4A/AEC` dynamic channel pool) `[推测]` |
| 5 | **11** | `0x7F025020` | `47` (`15`) | CPU0 | Edge | 27 MHz ÷1, `0x41EB0` (10 ms) | **Hotshoe / Flash / XLR Sync Timer** (`0x064CBA6A / B9A`, `0x090C51D0`) |
| 6 | **12** | `0x7F026000` | `48` (`16`) | CPU0 | Edge | 27 MHz | **Lens / AF Control Timer** (`0x06788ECE..9092`, `0x090CE550`) |
| 6 | **13** | `0x7F026020` | `49` (`17`) | CPU0 | Edge | 27 MHz | **Audio Capture/Playback DMA Timer** (`0x064BDA5C`) |
| 7 | **14** | `0x7F027000` | `50` (`18`) | CPU0 | Edge | 27 MHz | Dynamic/Spare (`0x067B7A4A/AEC` dynamic channel pool) `[推测]` |
| 7 | **15** | `0x7F027020` | `51` (`19`) | CPU0 | Edge | 27 MHz | **Grip / Accessory / Switch Timer** (`0x06734C98`) |
| 8–9 | **16..19** | `0x7F028000..9020` | `52..55` (`20..23`) | CPU0 | Edge | 27 MHz | **Dynamic Pool** (e.g. `0x067B7A4A / 7AEC` loads `ch` from `[r5+0x14]`) |
| 10 | **20, 21** | `0x7F02A000/20` | **`56, 57`** (`24, 25`) | **CPU3** | Level | 27 MHz (`tim_clk`) | **Linux 3.18.18 `arm,sp804` Clocksource & Clockevent** (`dtb.bin`: `timer@7f02a000`) |
| 11 | **22, 23** | `0x7F02B000/20` | **`58, 59`** (`26, 27`) | **CPU3** | Level | 27 MHz | **Reserved for CPU3 (Linux secondary SP804 pair)** (`loader3` `target=0x08`) |
| 12 | **24** | `0x7F02C000` | `60` (`28`) | CPU0 | Edge | 27 MHz, `0xD2F` (3,375 ticks) | **High-Rate Polling / Gyro / IBIS Timer** (`0x065867B2`: 8 kHz @ ÷1 or 500 Hz @ ÷16) |
| 12 | **25** | `0x7F02C020` | **`61`** (`29`) | **CPU1** | Edge | 27 MHz | **Mechanical Shutter (`MSHUT`) Real-Time Exposure Timer** (`0x0657BE42`, dedicated CPU1!) |

---

## 7. Serial Buses: PL022 SPI (7ch), I²C (5ch), PL011 UART (5ch) & Dedicated Serial (`0x7B193400`)

### 7.1 7-Channel ARM PL022 SSP/SPI (`0x7F040000..0x7F046000`) `[反汇编]`

- **Tables**: `0x070D50E4..0x070D50FC` (copied to RAM **`0x08AB472C`**), `0x06EC2D88`, `0x06FF4084`, `0x070C9EA4`, plus `loader2` (`0x0D50` & `0x5BFC`).
- **Registers (`0x0642C440..0x0642C51A`)**: Standard ARM PL022 — `+0x04` (`SSPCR1`: `bit 1` = SSE), `+0x08` (`SSPDR`: 16-bit FIFO port), `+0x0C` (`SSPSR`: `bit 0` TFE, `bit 1` TNF, `bit 2` RNE, `bit 3` RFF). Polled core transfer at `0x0642C43C`; wrappers at `0x06423222 / 27E / 2F8` and `0x064E6A24 / A78`.

| Ch | Base VA | Chip Select / Reset | Verified Slave Device & Protocol |
| :-: | :--- | :--- | :--- |
| **SPI0** | `0x7F040000` | — | **Image Sensor / System Companion** (initialized in `loader2`, polled table `0x06EC2D88` / `0x06FF4084`) `[反汇编][推测]` |
| **SPI1** | `0x7F041000` | — | **Gyro / IBIS / Sensor SPI** (`0x065695EC` → `0x06EC2D88`, callers `0x06726D28 / DEE4` `%c:\BIMC_%s.CSV` / `%c:\LOWREL%02d.csv` IBIS/OIS calibration!) `[反汇编]` |
| **SPI2** | `0x7F042000` | — | **Direct-addressed SPI2** (only channel with direct literal refs `0x7F042000` in `program.bin`!) |
| **SPI3** | `0x7F043000` | **CS `0x7F081C0C`** (`0x10000001` = active-high!) | **Multi-Function Companion PMIC + RTC + Audio Codec + Sub-MCU ASIC**! 3-byte packet `{addr_hi, (addr_lo&~1)|rd, data}`:<br/>• **RTC** (`0x0402..0x040C` BCD time + 16 B retention, `0x0670B298/CC`, `loader2`)<br/>• **PMIC GPIO** (`0x448..0x44E`, `0x06549C14` / `0x06549DF8`)<br/>• **PMIC Aux ADC** (`0x474..0x47F`, `0x06549E7C`)<br/>• **PMIC 4-ch LED PWM** (`0x600..0x608`, `0x06549CB0`)<br/>• **Audio Codec (`CDC_*`)** (`0x0647BF56/74/80/88`, `CDC_RecMuteOff / CDC_RecStop`) |
| **SPI4** | `0x7F044000` | Reset `0x7F082C40/301C`, Pwr PMIC `0x2000` | **EVF OLED Panel Driver IC** (`0x06484F9C -> 0x064E6A24(ch=4)`) `[反汇编]` |
| **SPI5** | `0x7F045000` | — | **Aux Display / Sensor / Flash SPI** (in `0x08AB472C` & `loader2`) `[反汇编]` |
| **SPI6** | `0x7F046000` | Reset `0x7F081C20/2818` | **Rear LCD Panel Driver IC** (init command stream from `eep_fix + 0x1A000`) `[反汇编]` |

### 7.2 5-Channel Exynos-Style I²C (`0x7F058000..0x7F058400`) `[反汇编]`

- **Tables**:
  - Main IRQ-driven driver (`arm_i2c.c`, `0x06498C4C..0x064997B8`): base table **`0x06FF1188..0x06FF1198`** (`0x7F058000 + ch*0x100`), RTOS event flags **`0x7C..0x80`** (`0x06FF119C..AC`), GIC INTIDs **`282..286`**, clock/reset via `0x7F038328`. Status error bit is **`bit 3`** (NOT bit 0). Public queue API: `0x066CE452(bus, addr8, tx, txlen, rx, rxlen)` → `0x066CE2C2`.
  - **Shutdown Polled I²C Driver (`0x0644DC42 -> 0x0644DB7C`)**: uses separate base table **`RAM 0x08AB4E00`** (`ROM 0x070D57B8`: `{0x7F058000..0x7F058400}` — **NOT a UART table and NOT `0x7B193400`!**), using SP804 Timer #1 busy-wait (`0x0644DC94`) when IRQs are off during `s5_fw_power_off_dram_sleep (0x0644F9BE)`.

| Bus | Base VA | INTID | 8-bit Addr (7-bit) | Verified Slave Device & Callsites |
| :-: | :--- | :-: | :---: | :--- |
| **I2C0** | `0x7F058000` | `282` | **`0x30` (`0x18`)** | **Headphone / Speaker Audio Amplifier** (`audio_hpamp_control_sync @ 0x064A0C44`, reset GPIO `0x7F081C14`, PMIC rails `0x80` & `0x100000`) |
| **I2C0** | `0x7F058000` | `282` | **`0x38` (`0x1C`)** | **NXP MMA8451Q/8452Q 3-Axis Accelerometer (Electronic Level → `0x08A9399C`)** (`0x0671CD52..D544`, IRQ on EXTI14 `0x7F086018` / INTID `414` → `0x0671D4D4`; *Wave-2 verified — NOT touchscreen*) |
| **I2C0** | `0x7F058000` | `282` | **`0x60` (`0x30`) & `0xA0` (`0x50`)** | **HDMI E-DDC Segment Pointer (`0x60`) & EDID EEPROM (`0xA0`)** (`0x06406536 -> 0x066CE4B0`, paired with HDMI PHY `0x06409B5C`) |
| **I2C0** | `0x7F058000` | `282` | **`0x70` (`0x38`)** | **ROHM RPR-0521RS Optical Proximity/ALS Sensor (EVF Eye Sensor → `0x08AA6E11`)** (`0x067710F6..1458`; *Wave-2 verified — NOT fuel gauge/touch*) |
| **I2C0** | `0x7F058000` | `282` | **`0xD0` (`0x68`)** | **System / LCD PMIC Power Sequencer #1** (`0x0647EA84..EB8A` near `AVIO_LCD_PowerDown` + polled shutdown write `reg 0x0C` at `0x0644FA24`) |
| **I2C0** | `0x7F058000` | `282` | **`0xD6` (`0x6B`)** | **USB-PD / Battery Charger / Secondary PMIC #2** (polled shutdown write `reg 0x0C` at `0x0644FA3A`) |
| **I2C1** | `0x7F058100` | `283` | dynamic (`[0x08AA7A60]`) | **HDMI / Display Control Bus #2** (`0x0640655C -> 0x066CE434(bus=1)`, called from `0x06409A7A / AF4` inside HDMI/PHY driver) |
| **I2C2** | `0x7F058200` | `284` | **`0x48` (`0x24`)** | **Cypress TrueTouch Gen4/5/6 Capacitive Touchscreen** (`0x0681CD60..0x0681D550`, Power `0x7F081C34`, Reset `0x7F08280C`, IRQ `0x7F082810` → **EXTI4 `INTID 404`**, live coords `0x090CD4F4` / `0x08DBD28C`; see `CAMERA_STATE_TELEMETRY_AND_TOUCH.md` §5) |
| **I2C3** | `0x7F058300` | `285` | **`0x42` (`0x21`)** | **16-bit Active-Low I²C GPIO Expander (Battery Grip / External Keys)** (`0x06517F22..0x0651801E`, IRQ **EXTI17 `INTID 417`**, polled by key scanner `0x06544ADE`) |
| **I2C4** | `0x7F058400` | `286` | — | Boot-initialized only (`0x0648A0A4(4)`), **0 runtime callers** in `program.bin` / `postboot1/3/5` |

### 7.3 5-Channel ARM PL011 UART (`0x7F050000..0x7F054000`) `[DTB][反汇编]`

- **Table**: `0x070D5130..0x070D5140` (`RAM 0x08AB4778`), paired with RTOS IDs `0x72, 0x74, 0x76, 0x78, 0x7A` (`0x070D5144`) and semaphore pointer array `0x06F492C0..D0` (`0x070D5158`). Input clock `apb_pclk = 13.5 MHz`.
- **Registers (`0x0648F51C..0x0648F5F0`)**: Standard ARM PL011 (`+0x00` DR, `+0x18` FR `RXFE/TXFF`, `+0x38` IMSC, `+0x40` MIS, `+0x44` ICR `0x7D0`).

| Ch | Base VA | INTID (SPI) | Owner | Status & Verified Role |
| :-: | :--- | :--- | :-: | :--- |
| **UART0** | `0x7F050000` | **`85`** (`53`) | **CPU3 (Linux)** | **Active Linux Serial Console** (`dtb.bin`: `status="okay"`, `console=ttyAMA,115200`; RTOS `def_inh` = `bx lr` stub!) |
| **UART1** | `0x7F051000` | `86` (`54`) | CPU0 | Disabled (`dtb.bin`: `disabled`; RTOS `def_inh` = `bx lr` stub) |
| **UART2** | `0x7F052000` | **`294`** (`262`) | **CPU0 (RTOS)** | **External STM32 Cortex-M0 `usbcharge` USB-PD / Charging MCU** (`0x06448B5E -> 0x06736944(2)`, watchdog `0x06448CAA..8EA6`; kept alive in recovery!) |
| **UART3** | `0x7F053000` | **`295`** (`263`) | **CPU0 (RTOS)** | **Hotshoe / DMW-XLR1 Audio Adapter & Flash Serial Bus** (`0x064CBCD2/E68`, `0x0651D4CA` `XLR_Audio_ChangeState`, `0x06821228`) |
| **UART4** | `0x7F054000` | `296` (`264`) | CPU0 | Disabled (`dtb.bin`: `disabled`; RTOS `def_inh` = `bx lr` stub) |

### 7.4 Dedicated Frame Serial TX Engine (`0x7B193400..0x7B19344B`) `[反汇编]`

- **True Driver**: **`0x067091F2..0x06709450`** (plus `0x0670AECE`, `0x06759478/DE`, and `loader2+0xD4C`), **NOT** `0x0644DB7C` / `0x08AB4E00`!
- **Register Map (`0x06709206..0x0670928C`)**:
  - `0x7B193400`: Mode / Frame Format (written `0x01020002`)
  - `0x7B193404`: Transfer Length / Timing (`0x304`, low 6 bits = frame byte length `4..32`)
  - `0x7B193408`: Reset / Control (written `0`)
  - `0x7B193430`: Status ACK (written `0x10` while busy, `0` when clear)
  - `0x7B19343C`: Trigger / Clear
  - `0x7B193444`: Busy Status (`bit 8` polled via `lsls #0x17; bpl`, timeout `0x10000`)
  - `0x7B193448`: Engine Enable (`1`; also referenced in `loader2+0xD4C`)
- **Role**: High-speed polled serial command interface for the **Sony IMX410 CMOS Image Sensor** (`0x067091F2..0x0670B20C`, chip-ID `0x81`, 23 readout modes @ `0x06FC2F44`, exposure `0x22..0x25`, LCG/HCG gain `0x58`; true L-Mount bus is `0x7B040000` Core #1 — see `LENS_AF_MOTOR_AND_XM4_BOXES.md` §2) `[反汇编]`.

---

## 8. Boot, Reset, Clock, Dual-Channel LPDDR4 & `dram_sleep` Hardware Sequences

### 8.1 AON SRAM (`0x70028000..0x7002BFFF`) & System Reset/AON (`0x7C0151F0..5203`) Layout `[反汇编]`

| Address | Width | Verified Role Across Boot / Runtime / Sleep |
| :--- | :---: | :--- |
| `0x70028000..97FF` | 6 KiB | Boot: `loader2` header (3 NAND pages from page 8 loaded by `loader1`); Shutdown: **`dram_sleep.bin`** (6 KiB) copied here by `0x0644F9BE` and executed |
| `0x70029CE0..CEF` | 4×u32 | **SMP Boot Mailbox Entry Pointers** for CPU0..CPU3 (initialized to `0xFFFFFFFF` by `loader1 @ 0x0084..A4`; `loader1 @ 0x0134..4C` publishes **`0x70029D00`** to `CE4/CE8/CEC`) |
| `0x70029CF0` | u32 | Secondary-core sync/status word (cleared to `0` by `loader1 @ 0x00B4`) |
| `0x70029CF4` | u8 | **Warm-Resume / `dram_sleep` Flag**: `1` = LPDDR4 preserved in Self-Refresh (`loader3` skips NAND reload of `program.bin`!) |
| `0x70029D00..9E93` | 404 B | `loader1` SRAM Trampoline (copied from `loader1+0x6B0..0x843`; writes `0x7C148000` VA0 remap and boots `loader2`) |
| `0x7002BFF0` | u32 | Initial Boot SP (top of 16 KiB AON SRAM) |
| **`0x7C0151D8`** | u32 | **Clock/Power Gate Register** (`dram_sleep @ 0x70028144` clears bits 29 & 8 via `& 0xDFFFFEFF`) |
| **`0x7C0151F0`** | u32 | **SoC Hard Reset Trigger** (write `0` then `1` after setting `0x7C0151F4 = 0x100`; used by `loader3` fault handler `0x0434..0x0444` and updater reboot) |
| **`0x7C0151F4`** | u32 | **Reset Reason / Fault DFSR+CoreID / AON Sleep Word 0**: `bit 8` (`0x100`) = reset request, `bits [11:10]` = faulting CPU ID, `bits [16:12]` = `DFSR[10,3:0]` (`loader3 @ 0x03C8..0x0428`) |
| **`0x7C0151FC`** | u32 | **AON Sleep Word 2 / Cross-Core Load Bitmap** |
| **`0x7C015200`** | u32 | **Faulting PC Latch (`r4`) / AON Sleep Word 3** (`loader3 @ 0x042C..0x0430`) |
| **`0x7C015210 / 240 / 250`** | u32 | **DDR / PLL Lock & Handshake Registers** (`loader2` `0x39B0`, `0x47B4`) |
| **`0x7C148000 / 04`** | u32 | **VA `0x00000000` Boot Window Remap** (`loader1` trampoline `0x828`, `loader2` `0x1AA0 / 4778`) |
| **`0x7C160148`** | u32 | **4-Bit SMP Core GO Gate** (`loader1 @ 0x00A8` writes `0xF` to release secondary cores from polling; `SGI 15` `0x064A8580` clears per-core bit before parking) |

### 8.2 Verified Cold-Boot & Warm-Sleep Sequences `[反汇编]`

1. **`loader1` (`0x00000000`, 4 KiB)**: Disables IRQ/FIQ/MMU/caches; splits by `MPIDR & 3`. Secondary cores enable per-core `GICC` (`CTL=1, PMR=0xF0`), poll `0x7C160148 == 0xF`, enter `WFI`. Core 0 clears `0x70029CE0..CEC = 0xFFFFFFFF`, sets `0x7C160148 = 0xF`, clears `0x70029CF0 = 0`, copies trampoline `0x6B0..0x844 → 0x70029D00`, reads 3 NAND pages (6 KiB, page 8) via `0x70021000` into `0x70028000`, publishes `0x70029D00` to `0x70029CE4/CE8/CEC`, enables `GICD (0x70001000 = 1)`, broadcasts **SGI 0** (`0x70001F00 = 0x01000000`), and jumps to `0x70029D00`.
2. **`loader2` (Header @ `0x70028000` → Body 32 KiB @ `0x7B100000`)**: Loads 16 NAND pages (32 KiB from page 11) to `0x7B100000`; initializes clocks/PLLs (`0x7C015000..5250`), SP804 Timer #1 (`0x7F020020` @ 1.6875 MHz), all 7 PL022 SPI (`0x7F040000..6000`), RTC/PMIC (`SPI3`, CS `0x7F081C0C`), and **Dual-Channel LPDDR4 Controller/PHY (`0x7C3C8000 / 8968 / 896C` & `0x7C3E8968`)**; remaps `0x7C148000/04` and loads `loader3`/`image3`.
3. **`loader3` (`0x80000000`, 48 KiB)**: Builds 4× 16 KiB L1 page tables (`0x86270000..C000`), programs all 416 GIC SPIs from `+0x6978`, initializes GPIO pinmux (`0x1148+`, `0x7F080000+`), loads `program.bin` to `0x06280000` unless warm-boot flag `*(u8*)0x70029CF4 == 1`, releases CPU0..2 to `0x06280004`, and parks CPU3 in `WFI` waiting on mailbox `0x80128000` (`!= 0xFFFFFFFF`).
4. **CPU3 Linux Hand-off (`zboot.bin @ 0x80120000`)**: Triggered by RTOS writing `0x80128000 = 0x80120000` + `GICD_SGIR = 0x00080002` (**SGI 2**). `zboot` disables IRQ/FIQ, cleans/invalidates I/D-cache & TLB, disables MMU/D-cache (`bic SCTLR, #0xD`), checks `MPIDR & 0xF03 == 3`, writes `*(u32*)0x80200000 = 3`, and jumps to `zImage` (`0x82300000`) with `r0 = 0`, `r2 = 0x822FF000` (DTB).
5. **Power-Off / `dram_sleep` (`0x0644F9BE` → `0x70028000`)**: Flushes EEPROM (`0x066BFE9A`), unmounts SD, sends polled I²C Bus 0 shutdown writes (`0x0644DC42`) to **`0xD0` (`reg 0x0C`)** and **`0xD6` (`reg 0x0C`)**, copies 6 KiB `dram_sleep.bin` → `0x70028000`, sets `0x70029CF4 = 1`, configures LPDDR4 Self-Refresh on **both PHY channels (`0x7C3C` & `0x7C3E`, offset `+0x188`)** (`0x70028150..78`), and masks `0x7C0151D8 &= 0xDFFFFEFF` before powering down the core domain while keeping LPDDR4 + AON SRAM alive.

---

## 9. Errata & Discrepancies Against Existing Repository Documentation

Every discrepancy below was directly proven by disassembly / raw byte inspection of the V2.90 binaries `[反汇编][DTB]`:

| # | Existing Doc & Location | Documented Claim (Erroneous / Inaccurate) | Binary-Verified Ground Truth |
| :-: | :--- | :--- | :--- |
| **1** | `notes/VERIFIED_FACTS.md` §11 (L198) | *"26 路 SP804 定时器（表 `0x06FF2A50` / IRQ 映射 `0x06FF1240`）"* | **`0x06FF1240` is NOT the SP804 IRQ map!** Bytes at `0x06FF1240..AC` contain `0..15` (SGIs) followed by `400..423` (GPIO EXTI INTIDs). SP804 IRQs `36..61` are bound via `def_inh` (`0x063B4812`) → `0x06554DA0(0..25)` and logical map `0x06FF2B20`. |
| **2** | `Luminol/.../hardware-and-fw.md` §3 (L113) & `notes/RE_SUBSYSTEMS.md` §2.2 (L184) | `hardware-and-fw.md`: *"专用串行 TX `0x7B193400..0x7B19344B`（帧驱动 `0x08AB4E00` / `0x0644DB7C`）"*<br/>`RE_SUBSYSTEMS.md`: *"0x08AB4E00 UART 表 — UART 驱动指针表+状态机"* | **BOTH ARE WRONG!** `RAM 0x08AB4E00` (`ROM 0x070D57B8`) is **`{0x7F058000, 0x7F058100, 0x7F058200, 0x7F058300, 0x7F058400}`** — the **5-channel polled I²C base table** used by `0x0644DC42 -> 0x0644DB7C` during `dram_sleep` shutdown (`0x0644FA24/3A`)! The actual `0x7B193400` dedicated serial driver is **`0x067091F2`**. |
| **3** | `Luminol/.../hardware-and-fw.md` §3 (L111) | *"PL011 UART（5 路）... 仅 RTOS 使用（Linux 无驱动）"* | **INCORRECT!** `dtb.bin` enables `uart@7f050000` (`status="okay"`, `console=ttyAMA,115200`), `loader3 + 0x6978` routes **UART0 (`INTID 85`) to CPU3 (`0x08`)**, and RTOS `def_inh` leaves INTID 85 as a `bx lr` stub. RTOS only uses **UART2** (`INTID 294`, `usbcharge` MCU) and **UART3** (`INTID 295`, Hotshoe/XLR); note that release `vmlinux` compiled out `CONFIG_SERIAL_AMBA_PL011` (`0` symbols in `kallsyms`), so UART0 is hardware-assigned to CPU3 but unused by release Linux. |
| **4** | `notes/RE_SUBSYSTEMS.md` §1.2 (L60) | `loader1` step 7: *"注册 `0x70028000` → `0x70029ce4/e8/ec` 三个 mailbox 指针"* | `loader1.bin @ 0x0134..0x014C` loads **`0x70029D00`** (NOT `0x70028000`) into `0x70029CE4/CE8/CEC` (secondary-core trampoline), and step 1 also clears `0x70029CE0` and `0x70029CF0`. |
| **5** | `notes/RE_SUBSYSTEMS.md` §1.3 (L109) | `loader2`: *"`@0x2E0 movt r0,#0x7f08`、`@0x2E8 movt r1,#0x7001` → UART（`0x7f08xxxx`）与 GIC（`0x7001xxxx`）地址装配"* | **DOUBLE ERROR!** `0x7F08xxxx` is **GPIO/Pinmux** (UART is `0x7F05xxxx`), and `0x7001xxxx` (e.g. `0x70010110`) is a **32-bit GPIO pad config data value** written into `0x7F08xxxx`, NOT a GIC MMIO address! |
| **6** | `qemu/pvc03v.c` (L72, L121–137, L2575) | ① Names `0x7F040000..6000` `PVC03V_FWUART_BASE` ("firmware-private serial");<br/>② Claims DTB SP804 IRQ `24` mismatches RTOS IRQ `36`;<br/>③ Sets `PVC03V_GIC_NUM_IRQ = 544` & `PVC03V_IRQ_KEY = 100`;<br/>④ Calls `0x7F000D00` "Coprocessor IPC ch 0" | ① `0x7F040000..6000` is **7× ARM PL022 SSP/SPI** (`0x0642C440`);<br/>② **No mismatch**: DTB `timer@7f02a000` is ch 20/21 (`SPI 24/25 = INTID 56/57`), matching ch 0 `0x7F020000` = `SPI 4 = INTID 36`;<br/>③ Real GIC-400 has **448 INTIDs (`0..447`)**, and INTID `100` is **DMAC0 ch 4** (`0x7F00002C bit 4`), while `0x7F02F000 / 0x7F03E000 / 0x7F03F000` are synthetic QEMU-only stubs;<br/>④ `0x7F000000/1000/2000` are **3× 16-ch System DMACs** (`48` channels, INTIDs `96..143`). |
| **7** | `notes/VERIFIED_FACTS.md` §1 (L58), §2 (L69), §6 (L139) | *"4GB 平铺恒等映射 ... virtual == physical 处处成立"* and *"物理地址 bit31 被内存控制器忽略，0x0xxxxxxx 与 0x8xxxxxxx 是同一块 RAM"* | Only true for **Bank 0 DDR** (`0x00000000..0x3FFFFFFF` Cached ↔ `0x80000000..0xBFFFFFFF` Uncached). **`0x40000000..0x7FFFFFFF`** is Device/MMIO (`+0x02002`) — Bank 1 DDR (`0xC0000000..0xFFFFFFFF`) has **no** low-VA alias (`0x06FF11B0` marks it `0x0000DEAD`). |
| **8** | `Luminol/.../hardware-and-fw.md` §3 (L109, L115) | ① Lists SP804 `0x7F02A000` as Linux timers without noting `0x7F02B000` (`INTID 58/59`);<br/>② Omits logical ADC channel gap `12..19` | ① `loader3 + 0x6978` routes **4** SP804 IRQs (`56, 57, 58, 59`) to CPU3 (`0x08`), plus `INTID 61` (Timer #25) to CPU1 (`0x02`);<br/>② ADC logical channels are non-contiguous (`0..11`, `20..26`, `27..30`), gated by `0x7F0382A0 bits [1:0]`. |
| **9** | `Luminol/.../hardware-and-fw.md` §3 (L112) | Lists only SPI3 (RTC), SPI4 (EVF), SPI6 (LCD) | **SPI3** (`CS 0x7F081C0C`) hosts a single **multi-function PMIC + RTC + Audio Codec (`CDC_*`) + Aux ADC + 4-ch LED PWM ASIC** (`0x0647BF56`, `0x06549C14/CB0/DF8/E7C`, `0x0670B298`), and **SPI1** (`0x065695EC -> 0x06EC2D88`) drives the **IBIS/OIS Gyro/Calibration subsystem**. |

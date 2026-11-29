# DC-S5 NAND controller and storage layout

> Baseline: `HEAD 44f87ad`. Nature: **read-only static RE** of `output/decrypted/program.bin`, `loader1/2/3.bin`, the installed 2 MiB NAND dump, `analysis/partitions.json`, the QEMU `pvc03v` NAND model, and the previously captured FTL mapping `output/qemu/feed_all.bin`.
>
> Scope: controller identity, register/command map, read/write/erase path, FTL/spare/ECC layout, partition-to-NAND mapping, and the `0x1FE0000/0x2000000/0x20A0000/0x20E0000` cluster. eep A/B selection semantics and LMCF payload rules are owned by `notes/EXP_FOLLOWUPS_2026-11-29.md` EXP-06 and `notes/OFFICIAL_SETTINGS_PERSISTENCE.md`; this note only covers their NAND layout and write cost.
>
> Evidence labels: **M** = measured (byte dump, QEMU trace, prior read-only capture); **C** = code-derived (disassembly, literals, data tables); **H** = hypothesis; **U** = unresolved.
>
> **Second pass (2026-11-29):** advanced the static chip-ID table, the FTL append/COW and L2P commit point, the `lens_hist` buffer provenance, the 287-block interpretation, and the block-level power-loss model. Added §3.4, §6.1, §7.4/§7.4.1. No QEMU run was needed; all new claims are static or from the existing measured dumps. Two working hypotheses were rejected: “`0x06360000` is a pure zero scratch buffer” (it is a camera/lens data buffer with two pointers) and “the FTL rewrites blocks in place” (it is log-structured with COW relocation and an L2P commit point).

---

## 0. Summary

| Item | Result | Evidence |
|---|---|---|
| Controller | **Panasonic pvc03v custom parallel NAND controller**, MMIO base `0x70021000`, 4 KiB register window, 16-bit register file | M/C |
| Type | **Raw parallel NAND**, not SPI NAND, not eMMC. 16-bit data port, byte-oriented command/address registers, R/B#, CE0..CE2, 4×512+8 page stream | C |
| IRQ | **No NAND IRQ found.** All boot and RTOS paths poll `+0x04/+0x06/+0x22/+0x40`; QEMU models no IRQ line | C/M (negative) |
| DMA | Boot uses PIO at `+0x1C`; RTOS uses an IPC-mediated sector DMA at `0x7F000D00` with a cache-cleaned 64 B descriptor | C/M |
| Geometry | 2048 B data + 64 B OOB = 2112 B physical page; 4×512 data + 4×8 user spare + 32 B ECC tail; 64 pages per erase block = 128 KiB; 65,536 pages = 128 MiB | M/C |
| FTL | 128 KiB block-level L2P: `u16 table[8000]` at `0x08CDFD38` (16,000 B, initialized to `0xFFFF`); 1024 B block bitmap at `0x08CE3BB8`; state at `0x08AA6E28`; command context at `0x08CDEC24` | C |
| FTL write | Block-mapped log-structured FTL; append within the current 128 KiB block, COW relocation when a new block is needed; L2P commit at `0x064061CC`; no erase-count table found; 287 logical blocks `L567..L853` are most likely the unallocated tail of the 854-block namespace | C/M/H |
| Chip ID | Read-ID command `0x8006`; accepted makers `AD/01/2C/98/EC/EF`; device classes `A1/D1/F1`, `AA/DA`, `AC/DC`, `D3/D5`; if `state+0x2A` is page size, the installed 2 KiB page is the `AA/DA` class | C/H |
| Raw vs FTL | First `0x1240000` (146 blocks) is raw/linear boot+program; `0x1240000..0x7D00000` is the FTL storage namespace (854 logical blocks) | M/C |
| `0x40xxxxxx` | **Not MMIO.** A software linear byte namespace: `0x40000000 + (nand_off - 0x1240000)`, valid `[0x40000000,0x46AC0000)`. Actual I/O goes through the 512 B sector engine | C (high) |
| `0x20E0000` | **`lens_hist` partition**, not an anonymous zero region. `0x06360000..0x063B0000` is a 320 KiB lens-data buffer, measured all-zero, written into `lens_hist` | M/C/H |

### Top 3 findings

1. **The NAND is a raw parallel device behind a proprietary polled controller, and the boot chain and RTOS use two different data paths.** Boot loaders read pages by PIO (`+0x1C`); the RTOS uses a block-level FTL and an IPC sector DMA. The DTB has no NAND node; Linux uses `slram`, so NAND is RTOS-private. **M/C**
2. **`0x40xxxxxx` is a software address convention, not a hardware aperture.** `0x06809784` subtracts `0x40000000` to obtain a sector index, then reads/writes a 512 B staging page at `0x08E9ACD8` and calls the sector engine `0x068609D0/0x0640758C`. The byte loop never dereferences `0x40xxxxxx`. This also means the “aperture” cannot be used as a DMA target or mapped to DDR. **C (high)**
3. **The FTL is block-mapped and log-structured, and the official Save & Exit writes ~641 KiB.** Writes append within the current 128 KiB block; when a new block is needed, the FTL allocates a free block, copies still-valid pages, writes the new data, and only then updates `L2P[logical]` at `0x064061CC`; the old block remains valid until that store. `0x068324CA` writes one 128 KiB eep slot, 512 B to each `eep_act`, 192 KiB to `history`, and 320 KiB to `lens_hist`. The commit touches up to 8 logical blocks; the exact physical program/erase depends on how full the append blocks are, so 1 MiB is an upper bound, not a measured per-save write. **M/C; H (exact append/GC policy)**

---

## 1. Controller identity, base, IRQ, DMA

### 1.1 What the controller is

| Claim | Evidence |
|---|---|
| Fixed MMIO base `0x70021000`, size `0x1000`, used identically by loader1 (`0x31A`), loader2 (`0x762`/`0x24E2`), loader3 (`0x800057C8/0x80005EEC/0x80005856`), and `program` (`0x06403xxx..0x064077xx`, `0x06809xxx`) | C |
| 16-bit register file; code often keeps `base+2` and uses 2-shifted displacements (e.g. `[r4,#0x56]` = `base+0x58`) | C |
| 16-bit data port at `+0x1C`; boot loader bursts 512 B per quarter and checks the spare byte after each quarter | C/M |
| R/B# polling and CE0..CE2 chip-select mask; loader3 supports `cs=0/1/2` and writes `~(0x100<<cs)` into `+0x0E` | C |
| Capability register `+0x6C`: low nibble = channel count (1 or 2); bit6 selects trigger variant `0x70` vs `0x30`. QEMU returns `1` | C/M |
| No `nand`/`mtd`/`mmc`/`emmc` strings in `program.bin`; no NAND node in `dtb.bin`; Linux cmdline uses `root=/dev/mtdblock0 slram=...` | M |
| The only MMC-class controller is the separate Panasonic SDHCI at `0x7C300000/0x7C302000/0x7C304000`; it is for the SD card, not the internal store | M/C |

**Conclusion:** it is a **raw parallel NAND** with a custom command sequencer and controller-side ECC. It is not SPI NAND (no SPI controller/CS, 16-bit parallel data port) and not eMMC (no CMD/DATA lines, no EXT_CSD, no SDHCI register set). **C**

### 1.2 IRQ

- No NAND interrupt handler, GIC enable, or IRQ ID was found in any boot stage or in the RTOS NAND function family. Every path polls the controller. **C (negative)**
- The QEMU `pvc03v` model has no IRQ line for the NAND block; it only maps the MMIO region at `0x70021000`. **M**
- If the real controller has an interrupt, its GIC ID is not referenced by any static path located here. **U**

### 1.3 DMA

| Path | Mechanism | Evidence |
|---|---|---|
| Boot loaders | PIO: repeated `ldrh [base+0x1C]` into RAM/SRAM; loader1 reads 16×16 halfwords per 512 B quarter | C/M |
| RTOS media copy | IPC channel 0 at `0x7F000D00`; 4×u32 registers. `0x0640C2EA` fills a 64 B descriptor at `0x06F165EC`, cleans it with `0x066C215C` (DCCIMVAC loop), sends header `0x02A00600` and a trigger write at `+0x04`. The engine copies one 512 B sector from the NAND FIFO to the descriptor destination and leaves the 8 B user spare at `+0x1C` | C/M (QEMU model) |
| Buffer rule | DMA buffers must be low-2 GiB (`bit31=0`); the engine adds `0x80000000`. The SDD path returns error `0xA` for a `bit31=1` buffer; the NAND read primitive also requires `bit31=0` | C/M |
| Controller-internal DMA | No descriptor/register block was positively identified. `+0x58` is a candidate, but its DMA semantics are not decoded; `+0x6C` is the capability register, not DMA | U |

The IPC DMA is a **system/coprocessor DMA**, not the NAND controller's own DMA. The controller's data port remains the FIFO endpoint. The eep/updater write path (`0x06809784` → `0x068609D0`) uses the CPU/staging sector engine; the `0x7F000D00` IPC DMA is used by the RTOS media-copy read path, not by the eep commit. **C/M**

---

## 2. Register map and command codes

Offsets are byte offsets into `0x70021000`. “Observed” means the value appears in a boot/RTOS path; bit names are tentative where marked.

### 2.1 Register map

| Offset | Width | Observed use | Evidence |
|---:|---|---|---|
| `+0x00` | 16 | Control/config; loader1 does a read-modify-write (`nand[0]=nand[0]`) as a self-refresh/init step | C |
| `+0x02` | 16 | Address/phase setup; `0x208` written before page commands | C |
| `+0x04` | 16 | **Command/trigger doorbell.** Write a command, then poll until it reads 0. Commands observed: `0x1`, `0x100`, `0x102`, `0x200`, `0x208`, `0x700`, `0x78E`-family, `0x8002`, `0x8006`, `0x180E`-family | C/M |
| `+0x06` | 16 | Ready/status. Bit0 = ready; bit4 = data-valid arm used by the RTOS scan | C/M (QEMU) |
| `+0x08` | 16 | Read-status / read-ID data byte (status `0xC0|fail`, ID low/high) | C/M (QEMU) |
| `+0x0C` | 16 | Config; bit1 cleared in page-read setup | C |
| `+0x0E` | 16 | Config/chip-select. High byte forced `0xFF00`; bit1 cleared; CS mask `~(0x100<<cs)` | C |
| `+0x10` | 16 | Mode/command byte: `0xFF`, `0x80`, `0x10`, `0x70`, `0x00` in page read/program sequences | C |
| `+0x12` | 16 | Column address / quarter select; low byte at `+0x12`, high byte at `+0x13` in byte mode | C |
| `+0x14` | 16 | Row/page address low 16 bits | C |
| `+0x16` | 16/8 | Row/page address high bits (24-bit page address) | C |
| `+0x18` | 16 | Raw NAND command code; `0x30` = read | C |
| `+0x1C` | 16 | **Data port.** 16-bit PIO read/write; 512 B data + 8 B user spare per quarter | C/M |
| `+0x22` | 16 | R/B# and operation status; code polls different bits per channel/operation (`0x0F` in QEMU) | C/M |
| `+0x40` | 16 | Controller control/status: write `0x10` to flush FIFO; write `1` to start/ack; write `0x1000`; poll bit8/bit5 | C/M |
| `+0x42` | 16 | Error/status; bit8 = read/probe failure | C |
| `+0x58` | 16 | Parameter/control; set to 0 in page-read setup | C |
| `+0x6C` | 16 | Capability: channel count + trigger variant | C/M |

The exact bit polarity of `+0x40` is not fully consistent with the old comments (`bit5 ready` vs shift `#23` testing bit8). Treat the table as observed use, not a datasheet. **C/H**

### 2.2 Command codes

| Code | Context | Meaning | Evidence |
|---:|---|---|---|
| `0x1`, `0x100`, `0x102` | Init/reset | Controller init/handshake sequence | C |
| `0x200` | Read | Next quarter / continue page stream | C |
| `0x208` | Read/program | Address/phase setup; also written to `+0x02` | C |
| `0x700` | Read | Queue next 512 B quarter inside the same page | C/M (QEMU) |
| `0x78E` / `0x7BE` / `0x7FE` | Read | Page-read trigger family; variant selected by `+0x6C` bit6 | C/M (QEMU) |
| `0x8002` | Status | Read status; returns `0xC0|fail` | C/M (QEMU) |
| `0x8006` | ID | Read chip ID into `+0x08/+0x09` | C/M (QEMU) |
| `0x683E` | Program | Page-program setup; data follows on `+0x1C` | M (QEMU model) |
| `0x7830` | Program | Finalize four-chunk RMW page write | M (QEMU model) |
| `0x1B2` / `0x182` | Erase | Block erase; QEMU erases 64 pages | M (QEMU model) |
| `0x180E`-family | Program | Observed in the page-program path; exact sequencer semantics not decoded | C/U |

The high-level `+0x04` commands are **controller sequencer commands**, not raw NAND opcodes. The raw read opcode `0x30` is written separately to `+0x18`. **C**

---

## 3. Page, spare, ECC, and erase-block format

### 3.1 Physical page = 2112 B

```
offset 0    : 512 B data quarter 0
offset 512  : 22 B spare 0  (8 B user + 14 B ECC/reserved)
offset 534  : 512 B data quarter 1
offset 1046 : 14 B spare 1  (8 B user + 6 B ECC)
offset 1060 : 512 B data quarter 2
offset 1572 : 14 B spare 2  (8 B user + 6 B ECC)
offset 1586 : 512 B data quarter 3
offset 2098 : 14 B spare 3  (8 B user + 6 B ECC)
```

- The controller’s data stream exposes **4 × 520 B** = 4 × (512 data + 8 user spare) = 2080 B. The remaining **32 B** (14+6+6+6) is controller-generated ECC/parity and is not exposed to the CPU. **C/M**
- The installed dump uses this exact 512+22 / 512+14 ×3 layout (`qemu/mk_flash.py`, `pvc03v_nand_block_offset`). **M**
- The boot loader checks the byte at `dest+0x200` (quarter 0 spare byte 0) for `0xC9`; the first boot metadata words are `C9 FF 92 00`. **M/C**
- Normal data pages use spare byte 0 = `0x59` (program path) or `0xDD` (resource/FTL path). Factory bad-block marker is `0x00` at spare byte 0; QEMU preserves `0x00` across erase. **C/M (QEMU)**; the firmware’s exact bad-block skip rule is **U**.

### 3.2 FTL spare metadata

The block scan uses quarter 0 spare bytes as follows:

| Spare byte | Value | Meaning | Evidence |
|---:|---|---|---|
| 0 (`+0x200`) | `0xC9` | Block **head** marker scanned by `0x06404688` | C |
| 0 (`+0x200`) | `0xBB` | Block **tail/commit** marker paired with the head | C |
| 0 (`+0x200`) | `0xDD` | Normal FTL data-block marker written by `0x06405FF0` | C |
| 0 (`+0x200`) | `0x59` | Program/loader-page marker (QEMU program pages) | M/C |
| 2..3 (`+0x202`) | BE u16 | Logical block number; `rev16` at `0x064045FC`, stored to state `+0x18` | C |
| 4..6 (`+0x204..+0x206`) | — | Sequence/auxiliary fields; `0x06404706` uses `+0x205/+0x206` | C/H |
| 7 (`+0x207`) | `0xFF` | BCH/ECC tail byte; validator `0x06403BCA` requires `0xFF` on each quarter | C/M (QEMU) |

State fields: `+0x0F` = pages per block (`1 << +0x11` = 64), `+0x10` = `0x3F` mask, `+0x11` = 6 shift (128 KiB “super-page”), `+0x18` = current logical block, `+0x60` = `0x10000` total pages (128 MiB). **C** (plus `notes/VERIFIED_FACTS.md §0` for `state+0x60`).

### 3.3 Erase block

- 64 pages × 2048 B = **128 KiB**. **C/M** (`pvc03v_nand_erase_block`; FTL mask `0x3F`; QEMU erase length `64*2112`).
- All top-level storage partition starts are 128 KiB aligned; `dtb` is the exception, a 4 KiB sub-partition at `+0x800` inside `zboot`’s block L326. The FTL allocates whole 128 KiB blocks. **M/C**
- ECC algorithm/strength: controller-side; QEMU calls it “BCH” with a 32 B tail. Exact BCH polynomial/strength is **U**.

### 3.4 Chip ID and geometry table

The NAND probe at `0x064048EC..0x06404A60` issues the read-ID command and decodes two bytes:

- `+0x04 = 0x8006` (read ID); read `+0x08` low byte and high byte. **C/M (QEMU)**
- Low byte → state `+0x0B` (maker), high byte → state `+0x0C` (device). **C**
- Accepted makers: `0xAD`, `0x01`, `0x2C`, `0x98`, `0xEC`, `0xEF` (`0x0640498E..0x064049AC`). **C**
- Accepted device pairs and geometry classes:

| Device ID | `state+0x2A` | `state+0x14/+0x15` | `state+0x2E` (decimal) | Likely page class | Evidence |
|---:|---:|---:|---:|---|---|
| `0xA1`, `0xD1`, `0xF1` | `0x400` | `0x0A` | `1000` | 1 KiB | C |
| `0xAA`, `0xDA` | `0x800` | `0x0B` | `2000` | 2 KiB | C |
| `0xAC`, `0xDC` | `0x1000` | `0x0C` | `4000` | 4 KiB | C |
| `0xD3`, `0xD5` | `0x2000` | `0x0D` | `8000` | 8 KiB | C |

- The installed device has 2048 B data pages; **if** `state+0x2A` is the page-size field, the 2 KiB class is `0xAA`/`0xDA`. The exact maker/device pair is **not in the binary**; it is read from hardware. **C/H**
- `state+0x0F = 1 << state+0x11 = 64` pages/block; `state+0x10 = 0x3F`; `state+0x60 = 0x10000` total pages (128 MiB) from the runtime state, not from the ID table. The ID-table `state+0x2E` values (1000/2000/4000/8000) are a **class/limit**, not the measured 1024-block device. **C/M**
- The installed image3 contains the same maker/device comparison at image3 offsets `0x5B80..0x5BF0`, so the boot stage and the RTOS use the same ID policy. **C**
- QEMU fabricates maker `0x98` + device `0xD3`; this is a model choice, not real hardware. The fabricated class is the 8 KiB row, so do not use QEMU’s ID-table state to infer the real page size. **M**
- ECC class codes `0x0A..0x0D` are stored but their exact BCH strength is **U**; the controller exposes a 32 B parity tail per page. **C/U**

---

## 4. Driver architecture and function map

### 4.1 Key RAM objects

| Address | Role | Evidence |
|---|---|---|
| `0x08AA6E28` | NAND/FTL device state/mirror. Fields used: `+0x00` flags, `+0x03` bit2 ready, `+0x05` error flag, `+0x0A` error code, `+0x0B` maker ID, `+0x0C` device ID, `+0x0E` maker-OK, `+0x0F` pages/block, `+0x10` block mask, `+0x11` block shift, `+0x13` device-OK, `+0x14/+0x15` geometry/ECC class, `+0x16` address shift, `+0x18` current logical block, `+0x22` R/B status, `+0x2A` page/geometry size, `+0x2E` block-count class, `+0x34` page buffer, `+0x38` spare buffer, `+0x50/+0x54/+0x58` new/old/current physical block, `+0x5C` current logical page, `+0x60` total pages | C |
| `0x08CDEC24` | Command context: `+0x00` count/arg2, `+0x04` sector/arg1, `+0x08` buffer, `+0x0C` op code, `+0x0E` partition unit, `+0x10` protection/flag, `+0x24` busy/done | C |
| `0x08CDFD38` | L2P table: `u16[8000]` (16,000 B), indexed by 128 KiB logical block; value = physical block number. Initialized to `0xFFFF`; actual device uses the first 1024 entries | C/M |
| `0x08CE3BB8` | Block bitmap: 1024 B = 8192 bits, 1 bit per block (used/free); sized for the 8000-block table | C |
| `0x08E9ACD8` | 512 B RMW staging page used by `0x06809784` / `0x068098B2` | C |
| `0x08AAA7C0` | Driver init flag; `0x08AAA7C4` driver state | C |
| `0x08AB4766` | u16 ready gate (`==1`); the same word is also used as a u32 write-depth counter by `0x06860964` | C |
| `0x06F492E0` | eep commit mutex | C |
| `0x06FAE67C` | 3×`{start,len}` protection table for the `0x068099B6` read wrapper | C |
| `0x06F0D9D8` | 198-entry eep page-tail validation table | C |

### 4.2 Function layers

| Layer | Functions | Role | Evidence |
|---|---|---|---|
| Low-level controller | `0x064036D4`, `0x06403704`, `0x06403728`, `0x06403772`, `0x06403794`, `0x064037B8`, `0x0640381C`, `0x06403A5C`, `0x06403B4E`, `0x06403BCA`, `0x06403E34` | Poll R/B, set CE/address, PIO burst, page read/write, spare/status check | C |
| FTL / block manager | `0x0640438C` (free-block allocate), `0x064044B6` (block copy/relocate), `0x064045E4` (L2P lookup), `0x06404B3E` (scan/init), `0x06404D90` (boot scan), `0x064050E2/0x064051B6/0x064052E8/0x06405426` (op handlers), `0x0640564E` (media read), `0x06405B6A` (DMA copy), `0x064061FA` (command dispatcher) | 128 KiB block FTL, spare decode, L2P update, copy/GC | C |
| Sector engines | `0x064074A8` (init), `0x064074B2` (single-page op), `0x0640758C` (sector write), `0x06407618` (page read), `0x064076D6` (command/erase wrapper), `0x06407758` (loader block write), `0x064077E2/0x064077FC` (begin/end) | 512 B sector read/write and updater commands | C |
| Updater byte layer | `0x06809784` (RAM→flash write), `0x068098B2` (flash→RAM read), `0x068099B6` (protected read wrapper), `0x06809992` (unprotected read wrapper) | Arbitrary byte/length over 512 B sectors | C |
| eep dispatchers | `0x068321AE` (8-mode write), `0x068322F6` (8-mode read), `0x068324CA` (commit) | eep shadow ↔ NAND and history/lens writes | C |
| Cache/lock | `0x066C215C` (DCCIMVAC range), `0x066C21C0` (DCCMVAC range), `0x066C2230` (`dsb sy`), `0x06860964/0x06860990` (mutex `0x11C` + sem 8 + depth counter) | Cache maintenance and serialization | C |

---

## 5. Storage layout

### 5.1 Raw boot region (`0x0..0x123FFFF`, 146 blocks)

| Region | Installed NAND offset | Size | Content / consumer | Evidence |
|---|---:|---:|---|---|
| `loader1` | `0x0..0x3FFF` | 16 KiB region (4×4 KiB copies + stubs) | Reset vector, NAND read primitive, multicore bring-up; consumed by boot ROM/loader1 | M/C |
| `loader2` header | `0x4000..0x57FF` | 6 KiB | loader2 head; loaded by loader1 to `0x70028000` | M/C |
| `loader2` body | `0x5800..0xD7FF` | 32 KiB | DDR/PMIC init, loads image3; loaded by loader2 to `0x7B100000` | M/C |
| `image3` | `0xD800..0x177FF` | 40 KiB | MMU/page-table setup, loads program; loaded by loader2 into the VA0 window | M/C |
| `loader3` (UPD only) | `0xA800` in the container | 48 KiB | Alternate/update-path loader; installed flash at `0xA800` is mostly erased, so the installed chain uses image3 at `0xD800` | M/C |
| gap | `0x17800..0x7FFFF` | ~418 KiB | Erased/unused; container loader3 area sits here | M/U |
| `program` | `0x80000..0x1066FFF` | `0xFE7000` | ThreadX main firmware; loaded to `0x86280000` (VA `0x06280000`) | M/C |
| gap | `0x1067000..0x123FFFF` | `0x1D9000` | Unknown; possibly program backup/bad-block reserve | U |
| storage base | `0x1240000` | — | Start of FTL-managed storage; exactly block 146 | M/C |

The container offsets for `loader2` (`0x1000`) and `loader3` (`0xA800`) are **UPD payload offsets**, not the installed NAND layout. `program` at `0x80000` does match the installed NAND offset. **M/C**

**image3 vs loader3 handoff:** the installed page-27 image3 contains its own NAND controller code (`0x70021000` literals at image3 offsets `0x5BDA/0x5F46`) and its own chip-ID probe table (`0xAD/01/2C/98/EC/EF` + device classes), and its read routine computes a destination near `0x06280000` (`0x5C02..0x5D9A`). No static reference to the separate loader3 page/offset `0xA800` was found in image3. This supports **image3 loading `program` directly**, with the 48 KiB loader3 UPD as an alternate/update-path build. The exact handoff is still **U** because image3 is shifted by its `0x200` wrapper and the entry/relocation is not decoded; the smallest test is a GDB break on image3’s NAND read and on `0x06280004/0x80000000`. **C/H/U**

### 5.2 FTL storage namespace and the `0x40` convention

- Storage base: `0x1240000` = physical block 146 = FTL logical block 0. **M/C**
- Logical byte namespace: `ap = 0x40000000 + (nand_off - 0x1240000)`. Valid window `[0x40000000, 0x46AC0000)` = `0x6AC0000` bytes = **854 logical 128 KiB blocks**. **C** (`0x06809B10=0x06AC0000`, `0x06809B14=0x46AC0000`)
- The 854 logical blocks can map to any of the 878 physical storage blocks (`P146..P1023`) via the L2P table. **C/M**
- 567 logical blocks (`L0..L566`) are allocated to the 43 data partitions; the separate `storage` manifest entry is a zero-size placeholder, not a data partition. The remaining 287 logical blocks (`L567..L853`) are not present in the captured table; §7.4 interprets them as the most likely free tail, but their runtime status is **U**.
- The captured L2P table has 310 free (`0xFFFF`) entries among `P146..P1022`; `P1023` is not in the captured table. 310 free physical − 287 logical blocks not in the capture = 23; the 24th block (`P1023`) is outside the capture. This is consistent with about **24 blocks (3 MiB) of overprovisioning** beyond the logical namespace, but `P1023` status is **U**. **M/C (arithmetic); H (interpretation)**

### 5.3 Important correction: `0x40xxxxxx` is not an MMIO aperture

`0x06809784` is a byte-granular **write** wrapper:

1. Checks `r1 - 0x40000000 < 0x06AC0000` and `r1 + len <= 0x46AC0000`.
2. Computes `sector = (r1 - 0x40000000) >> 9`.
3. For an unaligned head/tail, reads the 512 B sector into `0x08E9ACD8`, patches bytes, and writes it back via `0x068609D0`.
4. For full sectors, calls `0x068609D0` directly.

`0x068098B2` is the **read** counterpart: it reads sectors into the user buffer or staging page. `0x068099B6` adds the 3-entry protection-table check. **C (high)**

Therefore:

- `0x40DA0000`, `0x40DC0000`, `0x40E60000`, `0x40EA0000`, etc. are **logical byte addresses**, not CPU MMIO. No load/store in the path targets `0x40xxxxxx`.
- QEMU leaves `0x40000000..0x7FFFFFFF` unmapped unless `PVC03V_BANK1_LOW_ALIAS=1`; the firmware memory table marks it non-DRAM, so mapping it to DDR would be wrong. **M/C**
- The old `src/updater/flash_program.c` name `s5_flash_write_at` for `0x068099B6` is inconsistent with the disassembly; it is a protected **read** wrapper. **C**

### 5.4 Partition table

`NAND offset` below is the **logical offset** from the container/partition table (also the FTL namespace offset). `feed_all.bin` is a **P→L capture**: entry i is the logical block stored in physical block `146+i` (`0xFFFF` = free). The `P` column below is the inverse L→P mapping; “scattered (n)” means n blocks with non-contiguous P. `0x40` is the logical byte address; it is `—` for raw boot partitions. The manifest `storage` entry (index 4, size 0) is a zero-size placeholder at `0x1240000`; it declares the storage base and is not a data partition.

| Partition | NAND offset | Size | L (FTL) | P (feed_all) | `0x40` address | Loader/consumer | Ev |
|---|---:|---:|---|---:|---:|---|---|
| `loader1` | `0x0` | `0x1000` | raw | raw | — | boot ROM/loader1 | M/C |
| `loader2` | `0x4000` hdr / `0x5800` body | `0x1800` + `0x8000` | raw | raw | — | loader1/loader2 | M/C |
| `loader3` (UPD) | `0xA800` | `0xC000` | raw | raw | — | update path only | M/C |
| `image3` (installed) | `0xD800` | `0xA000` | raw | raw | — | loader2 | M/C |
| `program` | `0x80000` | `0xFE7000` | raw | raw | — | image3/loader3 | M/C |
| `postboot1` | `0x1240000` | `0x480000` | 0..35 | scattered (36) | `0x40000000` | program/UI/font | M/C |
| `postboot2` | `0x16C0000` | `0x20000` | 36 | 733 (`0x5BA0000`) | `0x40480000` | program/media | M/C |
| `postboot3` | `0x16E0000` | `0x7E0000` | 37..99 | scattered (63) | `0x404A0000` | program/media/log | M/C |
| `postboot4` | `0x1EC0000` | `0x20000` | 100 | 879 (`0x6DE0000`) | `0x40C80000` | program/update | M/C |
| `postboot5` | `0x1EE0000` | `0xE0000` | 101..107 | scattered (7) | `0x40CA0000` | program/update worker | M/C |
| `dram_sleep` | `0x1FC0000` | `0x1800` | 108 | 1007 (`0x7DE0000`) | `0x40D80000` | deep-sleep DDR retention | M/C |
| `eep_ow_a` | `0x1FE0000` | `0x20000` | 109 | 174 (`0x15C0000`) | `0x40DA0000` | eep commit A | M/C |
| `eep_ow_b` | `0x2000000` | `0x20000` | 110 | 173 (`0x15A0000`) | `0x40DC0000` | eep commit B | M/C |
| `eep_adj` | `0x2020000` | `0x20000` | 111 | 160 (`0x1400000`) | `0x40DE0000` | updater eep family | M/C |
| `eep_fix` | `0x2040000` | `0x20000` | 112 | 176 (`0x1600000`) | `0x40E00000` | updater eep family | M/C |
| `eep_act_a` | `0x2060000` | `0x800` | 113 | 192 (`0x1800000`) | `0x40E20000` | eep commit mode 4 | M/C |
| `eep_act_b` | `0x2080000` | `0x800` | 114 | 208 (`0x1A00000`) | `0x40E40000` | eep commit mode 5 | M/C |
| `history` | `0x20A0000` | `0x40000` | 115..116 | 190, 206 | `0x40E60000` | eep commit mode 6 | M/C |
| `lens_hist` | `0x20E0000` | `0x60000` | 117..119 | 222, 238, 254 | `0x40EA0000` | eep commit mode 7 | M/C |
| `music` | `0x2140000` | `0x360000` | 120..146 | scattered (27) | `0x40F00000` | audio samples | M/C |
| `osdover` | `0x24A0000` | `0xA00000` | 147..226 | scattered (80) | `0x41260000` | OSD/FDL font | M/C |
| `osddata` | `0x2EA0000` | `0xA80000` | 227..310 | scattered (84) | `0x41C60000` | OSD graphics | M/C |
| `fileinfo` | `0x3920000` | `0xE0000` | 311..317 | scattered (7) | `0x426E0000` | file info template | M/C |
| `ninsho_db` | `0x3A00000` | `0xA0000` | 318..322 | scattered (5) | `0x427C0000` | authentication DB | M/C |
| `koutei_kao` | `0x3AA0000` | `0x1C000` | 323 | 916 (`0x7280000`) | `0x42860000` | DYC0 test image | M/C |
| `wifi_info` | `0x3AC0000` | `0x20000` | 324 | 270 (`0x21C0000`) | `0x42880000` | WiFi info template | M/C |
| `menu_save` | `0x3AE0000` | `0x20000` | 325 | 155 (`0x1360000`) | `0x428A0000` | menu save | M/C |
| `zboot` | `0x3B00000` | `0x800` | 326 | 980 (`0x7A80000`) | `0x428C0000` | core3 trampoline | M/C |
| `dtb` | `0x3B00800` | `0x1000` | 326 | 980 (`0x7A80000`) | `0x428C0800` | Linux DTB | M/C |
| `zimage` | `0x3B20000` | `0x280000` | 327..346 | scattered (20) | `0x428E0000` | Linux kernel | M/C |
| `rootfs1` | `0x3DA0000` | `0x300000` | 347..370 | scattered (24) | `0x42B60000` | squashfs root A | M/C |
| `rootfs2` | `0x40A0000` | `0xA00000` | 371..450 | scattered (80) | `0x42E60000` | squashfs root B | M/C |
| `usbcharge` | `0x4AA0000` | `0x20000` | 451 | 343 (`0x2AE0000`) | `0x43860000` | USB charge MCU | M/C |
| `ipu_data` | `0x4AC0000` | `0x40000` | 452..453 | 359, 375 | `0x43880000` | IPU data | M/C |
| `ipu_code` | `0x4B00000` | `0x10000` | 454 | 391 (`0x30E0000`) | `0x438C0000` | IPU code | M/C |
| `rc_data` | `0x4B20000` | `0x40000` | 455..456 | 407, 423 | `0x438E0000` | RC data | M/C |
| `rc_code` | `0x4B60000` | `0x10000` | 457 | 439 (`0x36E0000`) | `0x43920000` | RC code | M/C |
| `nr_data` | `0x4B80000` | `0x40000` | 458..459 | 455, 471 | `0x43940000` | NR data | M/C |
| `nr_code` | `0x4BC0000` | `0x10000` | 460 | 487 (`0x3CE0000`) | `0x43980000` | NR code | M/C |
| `hm_c_prog` | `0x4BE0000` | `0x10000` | 461 | 503 (`0x3EE0000`) | `0x439A0000` | HM code | M/C |
| `hm_d_prog` | `0x4C00000` | `0x40000` | 462..463 | 519, 535 | `0x439C0000` | HM data code | M/C |
| `hm_c_ddr` | `0x4C40000` | `0x300000` | 464..487 | scattered (24) | `0x43A00000` | HM DDR code | M/C |
| `hm_d_ddr` | `0x4F40000` | `0x100000` | 488..495 | scattered (8) | `0x43D00000` | HM DDR code | M/C |
| `hm_d_nw` | `0x5040000` | `0x400000` | 496..527 | scattered (32) | `0x43E00000` | CDNN weights | M/C |
| `hm_d_nw_sng` | `0x5440000` | `0x400000` | 528..559 | scattered (32) | `0x44200000` | CDNN single-person | M/C |
| `hr_c_prog` | `0x5840000` | `0x10000` | 560 | 329 (`0x2920000`) | `0x44600000` | HR code | M/C |
| `hr_d_prog` | `0x5860000` | `0x40000` | 561..562 | 345, 361 | `0x44620000` | HR data code | M/C |
| `hr_c_ddr` | `0x58A0000` | `0x80000` | 563..566 | 377, 393, 409, 425 | `0x44660000` | HR DDR code | M/C |

`feed_all.bin` has 877 entries for `P146..P1022`, containing 567 unique L values (`L0..L566`) and 310 `0xFFFF` free entries; the P values above are a prior read-only capture, not re-measured in this session. **M (provenance: prior capture)**; the table is internally consistent with `stage6_pairs.bin` (`L=0/36/37/100/101/108` → `P=156/733/749/879/895/1007`). **M**

The sizes/offsets above are the V29 container table (`analysis/partitions.json`). The installed camera’s `program` is a different build (182 differing 4 KiB pages in `notes/PROGRAM_RAM_IMAGE_DELTA.md`), but the code layout and partition offsets are stable; do not use container bytes as live runtime data. **M/C**

### 5.5 The 16-block stride

Most bulk partitions map consecutive logical blocks with a **16-block physical stride** (L+1 → P+16), e.g. `postboot1` `P=156,172,188,...`, `postboot3` `P=749,765,781,...`. **M** (`feed_all.bin`; 60 of 62 intervals in `L37..L99` are +16). There is a wrap at `L54` (`P1021 → P158`) and one +17 interval, so the allocator is circular/zoned rather than a simple linear formula. This suggests a 16-way interleave/superblock allocator; the exact grouping unit is **H/U**. The eep/history/lens metadata cluster does **not** follow the stride; it occupies `P160..P254` (with `menu_save` at `P155` just below). **M/H**

---

## 6. The `0x1FE0000 / 0x2000000 / 0x20A0000 / 0x20E0000` cluster

### 6.1 What each region is

| Logical region | L | Physical P | Size | Commit write | Payload source | Evidence |
|---|---:|---:|---:|---:|---|---|
| `eep_ow_a` `0x1FE0000` | 109 | 174 (`0x15C0000`) | 128 KiB | `0x20000` | `0x062A0000` | M/C |
| `eep_ow_b` `0x2000000` | 110 | 173 (`0x15A0000`) | 128 KiB | `0x20000` | `0x062C0000` | M/C |
| `history` `0x20A0000` | 115..116 | 190 (`0x17C0000`), 206 (`0x19C0000`) | 256 KiB | `0x30000` | `0x06320400` | M/C |
| `lens_hist` `0x20E0000` | 117..119 | 222 (`0x1BC0000`), 238 (`0x1DC0000`), 254 (`0x1FC0000`) | 384 KiB | `0x50000` | `0x06360000` (all-zero lens buffer) | M/C |

- `0x20E0000` is **`lens_hist`**, not an anonymous zero partition. The 320 KiB source `0x06360000..0x063B0000` is written into it on every commit. **M/C**
- `0x06360000` is not a generic scratch area: the init routine `0x064A239C` writes two globals, `0x08E21F78 = 0x06360000` and `0x08E21F7C = 0x06361FF0`, using the pair table at `0x06F4A368`. The caller `0x06658B28` is in the camera/lens init family (it initializes the `0x090C5D30` block and the `0x08E21ED8` structure), so the buffer is architecturally a **lens data buffer** with two pointers at `+0` and `+0x1FF0`. **C/H**
- Despite that, no direct reader/writer of the two globals was found by literal search; the only direct code references to `0x06360000` are the eep read/write dispatchers (`0x06832204`, `0x0683234A`) and the relocation table. **C (negative)**
- Measured runtime RAM is **all zero** at `0x06360000..0x063B0000` (327,680 B, set `{0}`), including the `0x06380000` sub-range. The container `lens_hist` template is also all zeros. **M**
- The commit does **not** clear `0x06360000` before writing: it reads the buffer as-is in mode 7. The zero state can come from the zero NAND template being read back at boot (mode 7) or from untouched BSS; it is not a pre-write memset in the commit. **C/M**
- The read counterpart exists: `0x068323A6` calls `0x06832358` (modes 0..7), so mode 7 reads `lens_hist` back into `0x06360000` during boot/settings reload. This is why a zero NAND template produces a zero RAM buffer without a memset. **C**
- Working conclusion: in the observed firmware/body state, `lens_hist` is a **blank 384 KiB lens-history/lens-data area**; the first 320 KiB is rewritten with the current buffer on every eep commit (Save & Exit/settings save), not on every lens event. If lens code ever populated `0x06360000`, the commit would persist it, but no such writer was observed. **M/C; H (service/factory-only use)**
- `0x20A0000` is `history` (256 KiB); the commit writes 192 KiB (1.5 blocks). The runtime source `0x06320400` is structured, but no consumer beyond the NAND dispatchers was found, so it also looks like a service/diagnostic snapshot rather than live UI state. **M/C/H**
- The container `history` and `lens_hist` templates are all-zero; the runtime `history` source `0x06320400` is a structured 192 KiB record table (`notes/PROGRAM_RAM_IMAGE_DELTA.md §3.2`), so the commit replaces the zero template with live data. **M/C**
- The eep A/B pair is two adjacent logical blocks (L109/L110); physically the pair is `P174/P173`, i.e. still adjacent but reversed. **M**
- `eep_act_a/b` are 2 KiB logical partitions at `0x2060000/0x2080000`, but each occupies its own 128 KiB block (L113/L114; P192/P208). The commit writes only 512 B to each. **M/C**

### 6.2 How `0x068324CA` programs them

`0x068324CA` (Thumb) locks mutex `0x06F492E0`, validates the A shadow with `0x06832250`, and then calls the 8-mode write dispatcher `0x068321AE`:

| Mode | Target | Source | Length | When |
|---:|---|---|---:|---|
| 0 | `0x40DA0000` (`eep_ow_a`) | `0x062A0000` | `0x20000` | A selected (`0x08AA0952 != 0xAA`) and A valid |
| 1 | `0x40DC0000` (`eep_ow_b`) | `0x062C0000` | `0x20000` | B selected (`0x08AA0952 == 0xAA`) and A valid |
| 2 | `0x40DE0000` (`eep_adj`) | `0x062E0000` | `0x20000` | read/select path, not commit |
| 3 | `0x40E00000` (`eep_fix`) | `0x06300000` | `0x20000` | read/select path, not commit |
| 4 | `0x40E20000` (`eep_act_a`) | `0x06320000` | `0x200` | `0x0683220C` after commit |
| 5 | `0x40E40000` (`eep_act_b`) | `0x06320200` | `0x200` | `0x0683220C` after commit |
| 6 | `0x40E60000` (`history`) | `0x06320400` | `0x30000` | every commit |
| 7 | `0x40EA0000` (`lens_hist`) | `0x06360000` | `0x50000` | every commit |

**C** (literal pool `0x06832500..0x0683256C`; branch table `0x068321BE`).

The commit body is `0x0683257C..0x068325BA`; if the A validation returns 0, it skips the eep slot write but still executes modes 6 and 7. `0x0683220C` optionally writes modes 4/5 when `0x08AA0951 != 0` and the marker checks pass. **C**

### 6.3 Erase-block alignment and write amplification

- `eep_ow_a/b`, `eep_adj/fix` are exactly one 128 KiB block each. **M/C**
- `eep_act_a/b` are 2 KiB logical but each is alone in a 128 KiB block; only 512 B is written. **M/C**
- `history` is 2 blocks; the 192 KiB write covers block L115 fully and half of L116. **M/C**
- `lens_hist` is 3 blocks; the 320 KiB write covers L117, L118 fully and half of L119. **M/C**
- NAND cannot overwrite a programmed page without erasing its 128 KiB block. The FTL avoids this by appending new pages within the current block and relocating when a new block is needed. Therefore:
  - The official eep commit is itself a full 128 KiB shadow write, so a 64 B LMCF change is already **2048×** at the software level before any NAND block effect. **C**
  - If a caller used the byte layer for a 64 B LMCF-only update instead: 64 B → 512 B sector RMW → one 2 KiB page append (4×) in the common case; if the target page is already programmed or the block is full, a block COW can make it up to 128 KiB. **C/H**
  - 512 B `eep_act` change → one 2 KiB page append (4×) in the common case; a block COW is the worst case. The old “256× every time” reading is too strong; exact append/COW policy is **U**. **C/H**
  - A single Save & Exit writes **≈641 KiB of payload** (128 KiB eep + 1 KiB act + 192 KiB history + 320 KiB lens) across up to **8 logical blocks** (1 eep + 2 act + 2 history + 3 lens). The 8-block footprint is an upper bound on blocks touched, not a claim that all 8 are fully rewritten; the erase count depends on how full the append blocks are. **C/H**
- The 0x06809784 byte layer only does 512 B sector RMW; page append/block COW is the FTL’s job. There is no explicit erase call in the commit path; erase/relocation is implicit in the sector engine/FTL. **C/U** (exact erase op not decoded)

### 6.4 Why history/lens are partially written

The RAM shadows are 192 KiB (`0x06320400`) and 320 KiB (`0x06360000`), while the partitions are 256 KiB and 384 KiB. The commit writes exactly the shadow lengths, not the partition lengths. This leaves the last 64 KiB of each partition untouched by the commit. Whether the FTL leaves it erased, preserves old data, or rewrites it as part of a block RMW is **U**.

For `lens_hist`, the source is a lens data buffer with two pointers at `+0`/`+0x1FF0`, but the measured runtime buffer is all zero and no normal writer was found. The all-zero container template and the all-zero commit therefore look like a **blank/reset** operation, not a live lens-history save. The exact trigger that would populate the buffer (lens attach? service mode?) is **U/H**.

---

## 7. Read / write / erase path

### 7.1 Boot read path

```
loader1 0x31A
  -> poll +0x06 bit0
  -> +0x0E |= 0xFF00; +0x04=1; +0x10=0xFF; +0x0E=0xFE00
  -> +0x04=0x100, 0x102
  -> +0x12=0; +0x16=0; +0x10=0; +0x18=0x30
  -> +0x40 |= 0x10 (FIFO flush)
  -> +0x14 = page; +0x04=0x208; +0x04=0x100; +0x04=0x78E|variant
  -> poll +0x22 R/B; +0x40 |= 1; poll +0x40
  -> read 4×(512 B) from +0x1C, checking +0x42 bit8 and the 0xC9 spare magic
```

**C/M** (`src/boot/loader1.c` reconstruction; installed flash dump).

### 7.2 RTOS page/sector read

- `0x068099B6`/`0x06809992` → `0x068098B2` → `0x068609B6` → `0x064074B2`/`0x06407618` → `0x06403A5C`.
- `0x06403A5C` sets CE/row address, issues the `0x30` read command and `0x78E` trigger, polls R/B, and streams one 520 B quarter into the driver buffer (4 calls per 2 KiB page = 2080 B exposed; the 32 B ECC tail is not exposed). **C**
- The RTOS media copy uses `0x0640564E` → `0x06405B6A` → `0x0640C2EA` (IPC DMA), not CPU PIO. **C/M**

### 7.3 RTOS write path

```
0x06809784 (byte write)
  -> boundary check [0x40000000,0x46AC0000)
  -> sector = (addr-0x40000000)>>9
  -> unaligned: 0x068609B6 read sector -> patch 0x08E9ACD8 -> 0x068609D0 write
  -> aligned:   0x068609D0 write direct
0x068609D0
  -> 0x0640758C sector write engine
  -> 0x064061FA command dispatcher (op 0x20/0x30/0xF0..0xF4/0xF9/0xFC/0xFE)
  -> 0x0640381C page-program sequence:
       +0x0E |= 2; +0x40 |= 0x10; write 2×520 B to +0x1C;
       wait +0x22; +0x40 |= 1; +0x02=0x208; +0x04=0x100;
       +0x04 = 0x180E-family
  -> poll +0x40/+0x22 for completion/error
```

**C** (function bodies at `0x0640381C`, `0x064061FA`, `0x06809784`). The `0x180E`-family final command is observed but not fully decoded; QEMU models program finalize as `0x7830`/`0x8002`. **C/M/U**

### 7.4 Erase / FTL block management, append, and COW

- `0x064061FA` is the command dispatcher; op `0xF4` enters `0x06405426`, a block scan/validate path, not a simple erase. Op `0xF9` enters `0x06404B3E`, the large FTL reset/scan path. **C**
- `0x0640438C` allocates a free block by scanning the `0x08CE3BB8` bitmap; it sets state `+0x0A=0x16` if no free bit and `0x0A=0xE0` when a block is selected. **C**
- The write path is a **block-mapped log-structured FTL**: it appends within the current 128 KiB block; when a new block is needed, it uses COW relocation. The append path is the `state+0x58 != -1` branch at `0x06405F7C..0x0640600E`; the COW path is:
  1. If `state+0x58 == -1`, `0x06405F96..0x06405FA4` computes a target allocation index from the page index using state `+0x2C/+0x2E` and calls the allocator `0x0640438C`.
  2. `0x06405FB4..0x06405FF0` fills the new physical block’s spare bytes with `0xFF`, writes the logical block into spare[2:3], and sets spare[0] = `0xDD`.
  3. `0x06405FF4..0x0640600C` reads the old `L2P[logical]`; if it is not `0xFFFF`, the old physical block is saved in state `+0x54`.
  4. `0x06405C86` / `0x064044B6` copy still-valid pages from the old block to the new block. The routine `0x06405B8C` handles page-level copy and reports error `0x32` on a copy/read failure.
  5. `0x064061CC` is the **commit point**: `L2P[logical] = (state+0x58 - 1) >> shift`. Before this store, the old block remains the valid mapping; after it, the new block is valid. Then state `+0x50/+0x54/+0x58/+0x5C` are reset to `-1`.
- `0x064044B6` copies/relocates a block and rewrites its spare metadata; L2P/bitmap updates are in adjacent helpers, not all in this function. **C/H**
- `0x06404D90` is the boot scan that fills `0x08CDFD38` from the spare logical-block field. **C/M** (QEMU comments + `feed_all.bin`)
- **GC trigger:** there is no separate background GC thread in the located code. Relocation is synchronous: when a write needs a new block and the old L2P entry is valid, still-valid pages are copied before the new data is committed. If the free bitmap is exhausted, `0x0640438C` returns no block and the write fails with `0x16`. **C/H**
- **Wear leveling:** no erase-count table or age field was found. The allocator is a first-free-bit scan over `0x08CE3BB8`; wear leveling is implicit in COW and free-block reuse, not age-based. The 16-block stride in `feed_all` is an allocation pattern, not proof of an erase counter. **C/H**
- **The 287 “missing” logical blocks** `L567..L853` are not lost partitions: the namespace has 854 blocks, the 43 data partitions use `L0..L566`, and `L567..L853` are the most likely unallocated tail. The captured `feed_all` only covers used blocks, so “not captured” is the measured fact; “free tail” is the interpretation. **M/C/H**
- QEMU implements erase as 64 pages (128 KiB) on commands `0x1B2/0x182` and preserves a `0x00` bad-block marker. **M (model)**
- **Plane/channel mapping:** no explicit plane field was decoded. The controller exposes CE0..CE2 and a channel-count capability; the 16-block stride is consistent with an interleave/zone allocator, but it is not proof of a specific plane mapping. **C/H/U**
- **Cache program:** no cache-program command was identified. The program path writes a page’s quarters, issues the `0x180E`-family command, and polls `+0x22/+0x40`; QEMU models program finalize as `0x7830`/`0x8002`. **C/M/U**
- The exact firmware erase command and whether it erases before or after relocation is **U**. The 128 KiB granularity is **M/C**.

#### 7.4.1 Power-loss model

- **FTL new-block write:** when a new block is allocated, the L2P store at `0x064061CC` is the single commit point. Power loss before it leaves the old block mapped; after it leaves the new block mapped. The new block is written with a head marker (`0xC9`) and a tail marker (`0xBB`); `0x06404688` scans a block for these markers and repairs a mismatched head/tail page index. This is the new-block recovery mechanism. **C/H**
- **FTL append:** for a page appended within the current block, there is no L2P store. Page-program completion, the `0xBB` tail marker/page index, and the spare sequence fields determine the valid tail; a partially written page is detected by ECC/spare[7]=`0xFF` and the block scan can truncate/repair. **C/H**
- **eep A/B:** `0x068324CA` writes only one of the two 128 KiB eep slots (selected by `0x08AA0952`). The other slot remains the previous version. The A/B marker/sequence check at `0x06832138` (`+0x1FC/+0x1FE` vs `+0x3FC/+0x3FE`) selects the valid slot at boot. Power loss during one slot write leaves the other slot intact. **C/M (EXP-06)**
- **history/lens_hist:** these are single copies, not A/B, and the commit writes 1.5 and 2.5 blocks respectively. There is no multi-block transaction spanning all 8 blocks; a power loss between block commits can leave history/lens partially updated while eep remains valid. **C/H**
- **Sentinels:** eep page 208 tail `0xDF19` is a commit precondition; A/B markers `0x1234` and sequence numbers gate selection; block head/tail `0xC9/0xBB` and spare[7]=`0xFF` gate block validity. **C/M**
- **Unresolved:** whether the firmware intentionally tolerates a partially updated history/lens, or repairs it on the next mount, is **U**. The smallest experiment is an interrupted private-flash save at several points followed by a read-only boot. **U**

### 7.5 ECC and bad blocks

- ECC is controller-side; the CPU never computes parity. The 32 B tail per page is hidden from the 4×520 B data stream. **C/M**
- QEMU calls the algorithm BCH and masks the 8th user-spare byte on quarters 1..3 (`0xFF`) because the real controller does not expose the parity tail. **M (model)**
- The read-ID probe at `0x064048EC..0x06404A60` accepts makers `AD/01/2C/98/EC/EF` and device classes `A1/D1/F1`, `AA/DA`, `AC/DC`, `D3/D5`; the installed 2 KiB page is the `AA/DA` class under the page-size interpretation. See §3.4. **C/H**
- Factory bad-block marker `0x00` at spare byte 0 is preserved across erase by QEMU. The FTL scan selects blocks by `0xC9/0xBB` head/tail markers, so a block with `0x00` at spare[0] is simply not selected; no explicit “bad block” compare or table was located. **C/H/U**
- There is no separate bad-block table in the captured state; the L2P table + spare markers + bitmap are the only metadata found. **C/U**

### 7.6 Cache, flush, barrier, locking

| Mechanism | Address | Role | Evidence |
|---|---|---|---|
| DCCIMVAC range | `0x0640FDC8` | Clean+invalidate data cache by MVA (64 B loop); wrapper `0x066C215C` | C |
| DCCMVAC range | `0x0640FF3C` | Clean data cache by MVA; wrapper `0x066C21C0` | C |
| DSB | `0x066C2230` | `dsb sy` | C |
| NAND critical section | `0x06860964` / `0x06860990` | Mutex `0x11C`, semaphore 8, depth counter at `0x08AB4766` | C |
| IPC descriptor clean | `0x0640C302` | `0x066C215C(desc,0x40)` before the sector DMA kick | C |

- The eep commit takes mutex `0x06F492E0`; the updater takes mutex `0x11C` + semaphore 8. **C**
- Program completion is polled; there is no separate “flush” command beyond the program finalize/status poll. **C**
- The exact cache maintenance before every NAND write buffer is not exhaustively traced; treat DMA-visible buffers as requiring clean-before-write / invalidate-after-read. **H**

### 7.7 Measured checks used in this pass

| Check | Result | Evidence |
|---|---|---|
| `output/s5_program_ram.bin` `0x06360000..0x063B0000` | 327,680 B, set `{0}` (all zero) | M |
| `output/s5_program_ram.bin` `0x06320400..0x06350400` | 196,608 B, 71,120 nonzero, structured record data | M |
| `output/qemu/feed_all.bin` | 877 u32 entries for `P146..P1022`; 567 unique L values `L0..L566`; 310 `0xFFFF` | M |
| `output/decrypted/lens_hist.bin` | 393,216 B, all zero | M |
| `output/s5_flash_image3.bin` | 40,960 B; duplicate chip-ID comparison at offsets `0x5B80..0x5BF0` | M |

---

## 8. Unknowns and smallest next experiments

| # | Unknown | Smallest experiment | Success criterion |
|---:|---|---|---|
| U1 | Exact NAND maker/device ID and die geometry | Read state `+0x0B/+0x0C` at `0x08AA6E33/0x08AA6E34` through the service USB read primitive, or a short QEMU trace of the `0x8006` path. QEMU’s `0x98:0xD3` is fabricated | Real ID bytes; map to the §3.4 table |
| U2 | NAND IRQ existence/ID | QEMU `-trace enable=gic_*` during a 10 s NAND-heavy boot; static search for GIC enable writes near the NAND driver | No NAND IRQ hits ⇒ polling confirmed; a hit gives the ID |
| U3 | Exact erase command and pre-erase policy | Private `/tmp` flash + `PVC03V_FLASH_ALLOW_WRITE=1` + `PVC03V_NAND_TRACE=1`; force one block reuse; log `+0x04`, `+0x14`, `+0x18`, and the `0x064061FA` op | A complete erase sequence and whether it runs before or after L2P commit |
| U4 | Bad-block policy | Read spare[0] of a known bad block from a real dump/QEMU private image; decode `0x06404688` and the allocator | Whether `0x00` is skipped explicitly or simply never selected |
| U5 | GC threshold and wear policy | Capture L2P/free bitmap before/after two Save & Exit cycles on a private image; compare L→P and free count | Whether L2P changes, whether allocations enter `L567..L853`, and whether any erase counter exists |
| U6 | `eep_act` 2 KiB partition uses only first 512 B | Read both `eep_act` blocks before/after a commit; diff 2 KiB | Bytes beyond `+0x200` unchanged or erased; explains the 4× gap |
| U7 | `lens_hist` live vs blank, and the two `+0x1FF0` objects | Read `0x40EA0000` (real lens_hist) and `0x06360000` after attaching a lens; compare with a no-lens boot | Nonzero lens data appears only with a lens; object map at `+0/+0x1FF0` identified |
| U8 | `0x1067000..0x123FFFF` gap (1.9 MiB) after program | Dump the real region through the service read primitive; search for a second program copy/header | Contents/owner identified; backup vs bad-block reserve |
| U9 | image3 vs loader3 handoff | QEMU/GDB `hbreak` on image3 NAND read and on `0x06280004/0x80000000`; log the first jump | One path observed: image3 direct to program, or image3 → loader3 |
| U10 | 24-block overprovisioning / free-pool policy | Read L2P entries `L567..L853` and the free bitmap from a real camera; compare with the 310 free entries in `feed_all` | Free/reserved status and allocator preference |
| U11 | Power-loss atomicity of history/lens | Interrupt a private QEMU save at several points; reboot read-only and inspect `0xC9/0xBB` repair | Whether history/lens are partially updated and whether the mount repair fixes them |
| U12 | ECC algorithm/strength | Inject bit flips into a private flash page; see whether the driver corrects/relocates; static search for ECC registers | Correctable/uncorrectable behavior and BCH strength mapped |
| U13 | Exact `0x06406188` block-repair rule | Decode `0x06404688` fully and reproduce head/tail mismatch in a private image | Page-index mismatch rule and repair write identified |

---

## 9. Corrections to prior notes

1. **`0x40xxxxxx` is not an MMIO aperture.** It is a software linear byte namespace; `0x06809784` writes to `0x08E9ACD8`, not to `0x40xxxxxx`. The actual NAND I/O is through the sector engine `0x068609D0/0x0640758C`. **C (high)**
2. **`0x20E0000` is `lens_hist`, not an anonymous zero region.** `0x06360000..0x063B0000` is a 320 KiB **lens data buffer** initialized with two pointers (`0x08E21F78/7C` → `+0/0x1FF0`) but measured all-zero; the commit writes it as-is. The remaining 64 KiB of the 384 KiB partition is not written by the commit. **M/C/H**
3. **`0x068099B6` is a read wrapper, not a write.** `src/updater/flash_program.c` labels it `s5_flash_write_at`, but the body reads sectors into the user buffer (`0x068098B2` → `0x068609B6`). The write wrapper is `0x06809784`. **C (high)**
4. **The NAND partition table is not linear.** `feed_all.bin` shows a real L→P permutation with a 16-block stride for bulk partitions and a separate hot band for eep/history/lens. The logical NAND offsets in `partitions.json` are not physical block numbers. **M**
5. **QEMU’s NAND ID is fabricated.** `pvc03v` sets `nand_id=0xD398`, read back as `0x98:0xD3` (Toshiba), so the probe succeeds; this is not a real device ID. Do not use it to infer the installed chip. **M/C**
6. **The installed boot chain uses image3 at `0xD800`, not loader3 at `0xA800`.** The container’s `loader3` offset is a UPD payload offset; the installed page-27 image is image3. **M/C**
7. **The FTL is block-mapped log-structured with COW relocation, not an in-place block rewrite.** Writes append within the current block; when a new block is needed, the new block is written first and `L2P[logical]` is updated only at `0x064061CC`. The old block remains valid until that store. **C (high)**
8. **The 287 “missing” logical blocks are most likely the unallocated tail `L567..L853` of the 854-block namespace.** They are not lost partitions; the capture only covers used blocks. **M/C/H**
9. **The firmware has a static chip-ID policy.** Read ID `0x8006`; accepted makers `AD/01/2C/98/EC/EF`; device classes `A1/D1/F1`, `AA/DA`, `AC/DC`, `D3/D5`. Under the page-size interpretation, the installed 2 KiB page is the `AA/DA` class. **C/H**
10. **`program` is raw/linear.** The boot chain reads it at fixed page `0x80000`; it is outside the FTL namespace. The 1.9 MiB gap after it has no static reference and remains **U**. **M/C**

---

## 10. One-paragraph handoff

The DC-S5 stores everything in a **128 MiB raw parallel NAND** behind a **polled Panasonic pvc03v controller at `0x70021000`**. The first 18.25 MiB (`0x0..0x1240000`, 146 blocks) is raw/linear and holds loader1, loader2, image3, and program; `program` is raw and the 1.9 MiB gap after it has no static reference. The rest is a **block-mapped log-structured FTL with COW relocation** and an L2P table at `0x08CDFD38`, a free-block bitmap at `0x08CE3BB8`, and state at `0x08AA6E28`; the commit point is the `L2P[logical]` store at `0x064061CC`, so the old block remains valid until the new block is complete. The `0x40xxxxxx` values are a software byte namespace (`0x40000000 + nand_off - 0x1240000`), not MMIO. The chip-ID probe accepts makers `AD/01/2C/98/EC/EF` and device classes `A1/D1/F1`, `AA/DA`, `AC/DC`, `D3/D5`; the installed 2 KiB page is the `AA/DA` class if `state+0x2A` is page size. `lens_hist` is a 384 KiB lens-data area whose `0x06360000` buffer is initialized with two pointers but measured all-zero; the commit writes the first 320 KiB as-is. One Save & Exit writes ≈641 KiB of payload across up to 8 logical blocks; because the FTL appends 2 KiB pages and only relocates when a block fills, the “64 B LMCF write” is at least a page append and can become a block COW, not a fixed 128 KiB rewrite every time. The biggest open items are the exact maker/device ID, the exact erase command, the bad-block policy, the image3→program handoff, and the 1.9 MiB gap.

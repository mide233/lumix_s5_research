# EXP follow-ups 2026-11-29 — eep_act flags, eep commit, 0x06380000 reuse, image3/loader3, postboot LOAD, CDU descriptor

> Baseline: `HEAD f592edc`; official `program.bin` SHA-256 `fc496d62a91f6e9b1b84807183bb805bc546c9105d2938546b58a66ad9d132fe`; `loader3.bin` `67d44d7c2bb2…`; installed flash dump `output/s5_flash_A_0_2MB.bin` SHA `16fe439af20a…`; real RAM `output/s5_program_ram.bin`.
>
> Nature: **read-only static RE**. No source, QEMU, test, `official_firmware/`, `output/decrypted/`, `tools/` or `output/luminol/` file was modified. Only this note was created. Evidence labels follow `DC_S5_FIRMWARE_KNOWLEDGE_MAP §1.1`: **measured** / **code-derived** / **hypothesis**.
>
> Method: Thumb-2/ARM disassembly of `output/decrypted/program.bin` (VA `0x06280000`), `postboot1/3/5.bin`, `loader3.bin`, and the 40 KiB `image3` extracted from the physical-page dump (2112-byte stride). Cross-checked against `notes/EXP01_06320000_CONSUMERS.md`, `notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md`, `src/updater/container.c`, `qemu/pvc03v.c`, `luminol/mod/feat_lut.c`, and `playground/Lumix_Tool/payloads/lut/*`.

---

## 0. Summary

| EXP | Status | One-line result |
|---|---|---|
| EXP-01b | **advanced** | `eep_act+0x00/+0x02` are two independent `u16` boolean slot-status flags (only 0/1), not checksums and **not** the A/B selector. Boot sets both to 1. A/B selection uses `+0x1FC/+0x1FE` vs `+0x3FC/+0x3FE`. |
| EXP-06 | **advanced** | `0x068324CB` is a **bulk 128 KiB eep_ow shadow flush**, not a 64 B LMCF write. It validates 198 fixed page-tail words (incl. page 208 sentinel `0xDF19`), then writes A **or B** slot + history + a 0x50000 zero buffer. LMCF reaches NAND only if the A shadow is the page written. |
| EXP-08 | **partly resolved** | `0x06360000..0x063B0000` is a **zero-fill source buffer** that commit unconditionally writes to NAND `0x20E0000` (`0x50000`). No CPU literal points at `0x06380000`; the zero origin (untouched DDR vs early clear) is still unproven. Red line unchanged. |
| EXP-09 | **corrected** | `image3` is **not load-only**: it contains the same 4 GiB section-table builder at `0x10A0..0x10CC` that `loader3` has at `0x10A0..0x10CC`. Both are the same loader family; the installed page-27 image is `image3` (40 KiB). Exact image3→loader3 handoff remains unresolved. |
| EXP-10 | **advanced** | postboot LOAD header is 28 B, payload at `+0x1C`. `f3`=load base, `f1=f4=f3+size`, `f2`=BSS/reservation end, `f5/f6`=same-size source/staging range, entry=`f3`. Payload is plain Thumb, **not compressed**. |
| EXP-05 | **advanced** | CDU descriptor field map expanded: `+0x00 ch`, `+0x04 Y`, `+0x08 UV`, `+0x14 out_jpeg`, `+0x20 w`, `+0x24 h`, `+0x28/+0x2C` strides, `+0x3C packed`, `+0x44 sampling`; several fields remain unknown. |

**Most important correction to existing notes:** the direction of `0x06809784` / `0x068099B6` in `EXP01_06320000_CONSUMERS.md §2.2` is reversed. `0x06809784` copies **RAM → flash aperture** (write); `0x068099B6` copies **flash aperture → RAM** (read). The ownership conclusion for `0x06320400..0x06350400` is unchanged, but “boot fills it from NAND” vs “commit writes it to NAND” must be swapped.

---

## 1. EXP-01b — semantics of `eep_act +0x00` / `+0x02`

### Conclusion

`0x06320000 +0x00` and `+0x02` are **two independent 16-bit boolean slot-status flags**, written only as `0` or `1`:

- `+0x00` = status flag for slot 1 / `eep_act_a`
- `+0x02` = status flag for slot 2 / `eep_act_b`
- Normal runtime value of both = `0x0001` (hence the observed `01 00 01 00`).
- They are **not** checksums, not sequence numbers, and **not** the A/B selector. A/B selection is done exclusively by `+0x1FC/+0x1FE` (A) vs `+0x3FC/+0x3FE` (B).
- They gate menu-item substitution and service parameter values; they do not decide which 512-byte record is valid.

The human label “applied / valid” is a **hypothesis**; the field width, writers, readers and `==1` test are code-derived.

### Evidence

Readers (all test `u16 == 1`):

| Reader | Code | Notes |
|---|---|---|
| `0x066B941E` | `bl 0x066C1C46`; if ret != 1 → return 1; else `ldr r0,=0x06320000; ldrh r0,[r0,#2]; cmp #1` | reads `+0x02`; 18 static callers; EXP-01 QEMU hit already recorded |
| `0x066BAF22` | same shape; `ldrh r0,[r0,#0]` | reads `+0x00`; 7 static callers |
| `0x0B26229E` (postboot1) | `0x0B2622A4: ldr r0,=0x06320000`; `0x0B2622B4: ldrh r0,[r0,#2]`; `cbz` | reads `+0x02`; UI/color/font-side default path |
| `0x066C1C46` | `ldr r0,=0x062B5C26; ldrh r0,[r0]; bx lr` | **gate status word**, not `eep_act`; when it is not 1 both predicates return `true` regardless of the eep flag |

Writers:

| Writer | Code | Effect |
|---|---|---|
| `0x066BAF50` | `r1=0x06320000`, `r2=1`; if `r0==1` → `strh r2,[r1]`; if `r0==2` → `strh r2,[r1,#2]`; else return | sets one flag to 1; arg 1 → `+0x00`, arg 2 → `+0x02` |
| `0x066BAF64` | `r0=0x06320000`, `r1=0`; `strh r1,[r0]`; `strh r1,[r0,#2]` | clears both; **no direct BL caller found** (likely via pointer/state machine, or dead) |
| `0x06826A58` / `0x06826A5E` | `movs r0,#1; bl 0x066BAF50` then `movs r0,#2; bl 0x066BAF50` | boot init sets both to 1 |
| `0x0689A6F6..0x0689A716` | service handler: if `+0x00==0` → `0x068325F6` sets `0x08AA0951=1`, logs `0x19A`; then `bl 0x066BAF50` with the service argument (1 or 2) | only non-boot writer found; service mode can set one flag |

Readers consume the flags as capability bits:
- `0x0682BD10` / `0x0682BD68` replace menu item IDs `0x97/0xDA/0xE9` if the `+0x02` predicate is false.
- `0x06690E90`, `0x06691F84`, `0x06689B0E` choose service parameter `4` vs `1/2` based on `+0x00/+0x02`.
- `0x066A23A2` / `0x066A23C8` suppress a feature when `+0x02` is true.
- postboot1 `0x0B26229E` chooses a default path when `+0x02` is zero.

A/B selector is separate (`0x06832138`):
- `0x06832148: ldrh.w r3,[r7,#0x3FE]` (B marker `0x1234`)
- `0x0683214C: ldrh.w r0,[r5,#0x1FE]` (A marker `0x1234`)
- `0x06832172: ldrh.w r0,[r7,#0x1FC]` (A sequence)
- `0x06832176: ldrh.w r1,[r7,#0x3FC]` (B sequence)
- if B selected, `0x0683219A..0x068321AA` copies `0x200` bytes from `0x06320200` to `0x06320000`. That copy **does** overwrite A’s `+0x00/+0x02` with B’s values, but the selector itself never tests them.

`0x068C37CE` (updater `s5_eep_act_apply`) copies `flags<<7` bytes (`flags==4` → `0x200`) from `0x06320000` into the new container; it does not inspect `+0x00/+0x02`.

### Confidence

- Field width `u16`, values 0/1, writer/reader PCs, `==1` test, and “not the selector”: **code-derived high** (plus EXP-01 QEMU hits).
- Exact human meaning (“A applied” vs “A valid” vs “A enabled”): **hypothesis / unresolved**.
- `0x066BAF64` reachability: **unresolved** (no direct BL).

### Impact on S5/Luminol

- Do not use `0x06320000..0x06320400` as scratch. Changing `+0x00/+0x02` changes official menu contents and service parameters, not just a private flag.
- If a mod ever needs to force a slot status, the only safe writer is `0x066BAF50(arg)`; direct `strh` is equivalent but bypasses any caller-side ordering.
- The flags are already both 1 in normal operation; Luminol should treat them as read-only state.

### Smallest next experiment

In QEMU/service mode: `hbreak` `0x066BAF50` and `0x066BAF64`, record `r0`, caller LR, and `u16@0x06320000/+2` before/after:
1. normal boot → UI → Save & Exit;
2. service/USB command that reaches `0x0689A716`;
3. after applying one `eep_act_a` or `eep_act_b` update.

Success criterion: at least one non-boot hit identifies which external action sets flag 1 vs 2 and whether both are re-set on the next boot. Timebox 2 h. (This is the U1 experiment already listed in `EXP01_06320000_CONSUMERS.md`; it remains the right next step.)

---

## 2. EXP-06 — `0x068324CB` eep_ow commit and write path

### Conclusion

`0x068324CB` (Thumb entry `0x068324CA`) is **`s5_eep_ow_commit_save`**, but it is a **bulk shadow flush**, not a byte-level write of LMCF:

1. Locks mutex `0x06F492E0` via `0x066C23AC`.
2. Validates the **A shadow** `0x062A0000` with `0x06832250`.
3. If valid, chooses the NAND target from status byte `0x08AA0952`:
   - `0xAA` → write **B shadow** `0x062C0000` to flash aperture `0x40DC0000` (NAND `0x2000000`), `0x20000` bytes;
   - anything else (normally `0xBB`) → write **A shadow** `0x062A0000` to `0x40DA0000` (NAND `0x1FE0000`), `0x20000` bytes.
4. Unconditionally writes:
   - `history`: `0x06320400` → `0x40E60000` (NAND `0x20A0000`), `0x30000` bytes;
   - zero buffer: `0x06360000` → `0x40EA0000` (NAND `0x20E0000`), `0x50000` bytes.
5. Calls `0x0683220C`, which conditionally writes `eep_act_a/b` (modes 4/5, `0x200` each) when `0x08AA0951 != 0` and the `0xAA`/marker checks pass. Separately, the load/select path `0x06832276` sets `0x08AA0952` and copies `0x062B5C26` → `0x08AA0956`; commit itself copies `0x08AA0956` → `0x062B5C26` when the latter is ≥2.
6. Releases the mutex.

LMCF at `0x062BA000` is **inside the A shadow** (`0x062A0000 + 0x1A000`) and is **read, not written**, by commit. It reaches NAND only when the A slot is the target (status `0xBB`). If status is `0xAA`, commit writes the B shadow; Luminol does not explicitly mirror A→B, so LMCF persistence in that case is unexplained. This is the main open risk.

### Evidence

Entry and callers:
- `0x068324CA: 70b5 push {r4,r5,r6,lr}`; `0x068324CC: ldr r5,=0x06F492E0`; `0x068324D0: bl 0x066C23AC` (mutex).
- Official menu state machine calls it at `0x0647502C` (`bl 0x068324CA`), then sets a saved-state byte and calls `0x0681DDB2`.
- Other callers: `0x066BFF1E`, `0x0682342A`; `0x068323A6` is the **load/reload** counterpart, not the save.

Validation (`0x06832250`):
- `r2 = 0x06F0D9D8` (literal at `0x06832564`).
- loops 198 entries (`0xC6`); each entry is `(u16 index, u16 expected)`.
- checks `u16 @ buffer[index*2] == expected`.
- indices are `page*0x100 + 0xFF`, i.e. `u16 @ buffer[page*0x200 + 0x1FE]`.
- 198 of 256 pages are checked; pages 120–145, 149, 152–157, 176–205 (selected) are skipped because they are user-writable.
- **page 208** is checked and expected `0xDF19` — this is exactly `LMCF` sentinel `0x062BA1FE`. If Luminol overwrites it, the entire 128 KiB eep page write is skipped (only history + zero buffer are written), and the retry counter `0x062B5C10` is decremented with log code `0x2B000002`.

Write backend direction (correction to EXP-01):
- `0x06809784` copies bytes from `r0` (RAM buffer) to `0x40000000 + offset` (`r1`): loop at `0x068097DE` `ldrb r3,[r0],#1` … `strb r3,[r2],#1`. **This is a flash write.**
- `0x068098B2` copies bytes from `0x40000000 + offset` to `r1` (RAM destination): loop at `0x0680990A` `ldrb r3,[r1],#1` … `strb r3,[r6],#1`. **This is a flash read.**
- Therefore `0x068321AE` is the **write dispatcher**; `0x068322F6` is the **read dispatcher**.

Exact addresses/offsets:

| Region | RAM shadow | NAND offset | Flash aperture | Length |
|---|---|---:|---:|---:|
| `eep_ow_a` | `0x062A0000` | `0x1FE0000` | `0x40DA0000` | `0x20000` |
| `eep_ow_b` | `0x062C0000` | `0x2000000` | `0x40DC0000` | `0x20000` |
| `eep_adj` | `0x062E0000` | `0x2020000` | `0x40DE0000` | `0x20000` |
| `eep_fix` | `0x06300000` | `0x2040000` | `0x40E00000` | `0x20000` |
| `eep_act_a` | `0x06320000` | `0x2060000` | `0x40E20000` | `0x200` |
| `eep_act_b` | `0x06320200` | `0x2080000` | `0x40E40000` | `0x200` |
| `history` | `0x06320400` | `0x20A0000` | `0x40E60000` | `0x30000` |
| zero buffer | `0x06360000` | `0x20E0000` | `0x40EA0000` | `0x50000` |

LMCF mapping:
- `0x062BA000 - 0x062A0000 = 0x1A000`; page 208; NAND A-slot offset `0x1FE0000 + 0x1A000 = 0x1FFA000`.
- NAND B-slot offset (if mirrored) `0x2000000 + 0x1A000 = 0x201A000`.

Load/reload path:
- `0x068323A6` locks the same mutex, conditionally calls `0x06832358` (sum of 8 read modes via `0x068322F6`), then `0x06832276` (select + verify), `0x06663A44`, `0x06832138` (A/B normalize), unlock.
- `0x06832358` calls modes 0..7; each mode calls `0x068322F6`, which calls `0x068099B6` (flash read). Thus normal boot/reload can overwrite both shadows from NAND.

QEMU proof boundary:
- `qemu/pvc03v.c:2104-2114`: when `nand_writable == false`, PROGRAM is **acknowledged and ignored**, with no `nand_status_fail`. A test that checks only return value will falsely pass.
- `qemu/pvc03v.c:4896`: `nand_writable = getenv("PVC03V_FLASH_ALLOW_WRITE") != NULL && strcmp(...,"0") != 0`.
- `qemu/pvc03v.c:4904-4908`: `PVC03V_FLASH_SAVE` requires `ALLOW_WRITE=1`; save happens on clean QEMU exit.
- QEMU can prove: which NAND pages changed, which slot is selected, byte content, CRC/sentinel.
- QEMU cannot prove: real NAND program/erase timing, wear, power-loss atomicity, FTL bad-block behavior, or real A/B selection at cold boot.

### Confidence

- Entry address, call graph, validation table, target selection byte, write lengths, and flash offsets: **code-derived high**; NAND/A-B slot mapping is backed by `analysis/partitions.json` offsets and the `0x40000000 + (off-0x1240000)` aperture rule.
- “status `0xAA` means write B / `0xBB` means write A”: **code-derived high** (branch is explicit), but the semantic reason is hypothesis.
- “LMCF persists on real camera even when B is written”: **unresolved** — needs a measured A/B shadow comparison. Do not claim it is explained.

### Impact on S5/Luminol

- The sacred `0xDF19` is not just a marker; it is a **commit precondition** checked by `0x06832250`. Corrupting it silently downgrades commit to a history/zero-only write.
- Writing LMCF at `0x062BA000` is necessary but not sufficient: the correct eep_ow shadow must be the one selected for NAND write. Luminol currently does not read `0x08AA0952` or mirror A→B.
- Commit rewrites `history` and the `0x06360000..0x063B0000` zero buffer on every call. Do not call it casually from a hot path.
- Do not parse the return value: `0x068324CA` returns the mutex-release result, not a per-page status.

### Smallest next experiment (safe, private flash only)

1. Copy `output/qemu/flash_full.bin` to `/tmp/exp06_flash.bin`.
2. Boot with `PVC03V_FLASH_ALLOW_WRITE=1 PVC03V_FLASH_SAVE=/tmp/exp06_saved.bin` and a private flash.
3. At the UI, read and log `u8@0x08AA0952`, `u16@0x062B5C26`, `u16@0x062BA1FE`, and the first 16 B of `0x062A0000` / `0x062C0000`.
4. Write a 64 B LMCF pattern + keep `0xDF19`; call `0x068324CB`; cleanly exit.
5. Diff `/tmp/exp06_flash.bin` vs `/tmp/exp06_saved.bin` at `0x1FE0000`, `0x2000000`, `0x20A0000`, `0x20E0000`.
6. Reboot from `/tmp/exp06_saved.bin` (read-only) and read `0x062BA000`, both NAND slots, and `0x08AA0952`.
7. Repeat once to observe A/B ping-pong.

Success: LMCF bytes appear in exactly one eep slot; the status byte predicts which; after reboot the same bytes are in `0x062A0000` (or the selected shadow). If LMCF appears only in A when status says B, the mirroring assumption is wrong and Luminol needs an explicit A→B copy.

---

## 3. EXP-08 — who zeros/reuses `0x06380000..0x063B0000`

### Conclusion

`0x06360000..0x063B0000` is a **320 KiB zero-fill source buffer** used by the official save path, not a free overlay:

- The only code references to the base are the **write dispatcher** `0x06832204` (`r0=0x06360000`, `r1=0x40EA0000`, `r2=0x50000`) and the **read dispatcher** `0x0683234A` (`r0=0x40EA0000`, `r1=0x06360000`, `r2=0x50000`).
- There is **no** literal/immediate reference to `0x06380000`, `0x06390000`, `0x063A0000`, or `0x063B0000` anywhere in `program.bin` (0 hits for each exact value).
- Commit `0x068324CA` **unconditionally** writes this 0x50000 buffer to NAND `0x20E0000` on every Save & Exit. Therefore any Luminol data placed there is copied to NAND, even if no runtime reader ever touches it.
- Real camera RAM is all zero in this range; the program image is all `0xFF` there; QEMU’s flash at `0x20E0000` is all `0xFF`. So the zero is **not** explained by a plain image load.
- Two candidates remain: (a) DDR starts zero and the boot path never writes this range (BSS-like untouched memory), or (b) an early memset clears it. No CPU memset with this destination has been located.

The earlier “`0x06380000` is a hard red line” is still correct, but the reason is sharper: it is not merely “unknown”; it is a buffer that official Save & Exit dumps to NAND.

### Evidence

- `0x068321FE..0x06832206`:
  `ldr r1,=0x40EA0000; mov.w r2,#0x50000; ldr r0,=0x06360000; b 0x068321CE → bl 0x06809784` (write).
- `0x0683234A..0x06832352`:
  `ldr r1,=0x06360000; mov.w r2,#0x50000; ldr r0,=0x40EA0000; b 0x06832318 → bl 0x068099B6` (read).
- `0x068324CA` always calls `0x068321AE` with modes 6 and 7 (`0x0683259C`, `0x068325A2`), regardless of the A-shadow validation result.
- `notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md §4.3.2` already records RAM all zero and the `0x068321FE` path; this note adds the direction correction and the unconditional-save consequence.
- `notes/PROGRAM_RAM_IMAGE_DELTA.md §3.4` records the image `0xFF` vs RAM `0x00` split.
- `qemu/pvc03v.c:465-467` (comment): reads beyond the captured NAND image return erased-flash `0xFF`. QEMU flash at `0x20E0000` was measured `FF` in `/tmp/exp04_flash.bin`.
- No `movw/movt` pair constructs `0x0636xxxx`/`0x0638xxxx`; the only exact literal is `0x06360000` (3 sites: `0x064A23DC` data table, `0x06832204`, `0x0683234A`).

### Confidence

- “Commit unconditionally writes this range to NAND `0x20E0000`”: **code-derived high**.
- “No direct CPU literal to `0x06380000+`”: **code-derived high (negative)**.
- “Zero origin = untouched DDR vs early memset”: **unresolved**. Real RAM zero is **measured**; the writer is not.
- “If Luminol writes there, Save & Exit copies it to NAND”: **code-derived high**.

### Impact on S5/Luminol

- Keep `0x06380000` as an absolute no-write line. The nominal module window must remain capped at `0x06380000`; current Luminol BSS ends `0x0637E1F3`, leaving only 7,693 B.
- A sentinel placed at `0x06380000` is not merely “possibly reused”; it will be persisted to NAND `0x20E0000` on Save & Exit. If the next boot’s load path runs mode 7, it comes back.
- Do not use this range for LUT/JPEG/scratch even if it reads zero.

### Smallest next experiment

QEMU, private flash, no long soak:
1. From reset, set write watchpoints on `0x06360000` and `0x06380000`; boot to UI. Record any PC/LR.
2. At UI, write `0xAA` sentinel at `0x06380000` and at `0x06360000`.
3. Run official Save & Exit; cleanly exit with `FLASH_SAVE`.
4. Read NAND `0x20E0000` and check for `0xAA`.
5. Reboot from the saved image and read `0x06380000`.

If no boot write hits and the sentinel survives until Save & Exit but appears in NAND, the “untouched zero buffer dumped on save” model is confirmed. If a boot write hits, record the writer and re-grade.

---

## 4. EXP-09 — image3 vs loader3 roles

### Conclusion

`image3` is **not** a load-only stage that merely fetches `loader3`. The installed 40 KiB image at flash page 27 contains the same loader3-family reset/MMU/page-table code:

- vector table at `0x0`, reset at `0x50`;
- low/high section-table builders; the high-half loop `0x10A0..0x10CC` writes 256 section descriptors into the high-half table at `0x86278000` (the adjacent low-half table is `0x86270000`);
- MMU setup at `0x4B0`;
- dispatch literals `0x80128000` and `0x06280004` at `0x4C4/0x4C8`.

`loader3.bin` (48 KiB) is a **different build of the same stage**, also with reset `0x50`, page-table builder `0x4CC`, MMU setup `0x4B0`, dispatch `0x330`. Its RAM dump at `0x80000000` equals the decrypted partition.

Therefore the claim in `DC_S5_FIRMWARE_KNOWLEDGE_MAP §3.3` that “image3 has no page-table literal; only loader3 builds the table” is **false for the installed image3**. Both builds contain the builder. The older `VERIFIED_FACTS` claim that image3 builds the table is supported by bytes, but it is not exclusive to image3.

What is still unresolved is the **handoff**: the installed flash page 27 is image3; the manifest’s `loader3` offset `0xA800` is a UPD-container offset, not the installed flash page, and the installed flash at logical `0xA800` is `FF`. We cannot prove from static data whether image3 loads the separate 48 KiB loader3, or whether the page-27 image is self-contained and loader3 is an alternate/update-path build.

### Evidence

Address/load table:

| Stage | Flash location | Size | Load/entry | Key evidence |
|---|---|---:|---|---|
| loader1 | pages 0..7, 4 KiB/redundant copy | 4 KiB | VA 0, reset `0x4C` | `RE_BOOTCHAIN §2`; flash dump |
| loader2 header | pages 8..10 | 6 KiB | SRAM `0x70028000`, entry `0x4C` | `RE_BOOTCHAIN §3`; loader1 call `(8,0x1800,0x70028000)` |
| loader2 body | pages 11..26 | 32 KiB | DRAM `0x7B100000`, entry file `0x1800` | `RE_BOOTCHAIN §3`; `src/boot/loader2.c` |
| **image3** | logical `0xD800` (page 27), physical dump offset `0xDEC0` (2112-B stride) | **40,960 B** (20 pages) | **VA 0, reset `0x50`** | extracted bytes SHA `17b4cc52e1d36f109884f4f36ab057520f7a953797b502e11a56895d0c341aa9`; vector + `0x10A0` page-table loop |
| **loader3** | UPD container offset `0xA800`, 48 KiB | **49,152 B** | **VA `0x80000000`, reset `0x50`** | decrypted SHA `67d44d7c2bb2…`; RAM dump equal; `src/boot/loader3.c` |
| program | flash `0x80000` | 16 MiB | VA `0x06280000`, reset `0x06280004` (ARM) | `VERIFIED_FACTS`; flash + RAM first word |
| zboot | UPD offset `0x3B00000` | 2 KiB | `0x80120000` | `VERIFIED_FACTS`; RAM equal |

image3 extraction check:
- `output/s5_flash_A_0_2MB.bin` physical-page stride is 2112 (`2048 + 64`).
- page 27 data begins at `27*2112 = 0xDEC0`.
- de-interleaving 20 pages (`d[0xDEC0+i*2112 : +2048]`) yields exactly `output/s5_flash_image3.bin` (SHA `17b4cc52…`).
- the same 40 KiB appears again at page 91 (`0x2EEC0`) — the “twin” copy.
- pages 47..50 after image3 are `FF`, so the loader2 48 KiB read (`0x1B, 0xC000, 0`) includes image3 + 8 KiB erased padding.

image3 code evidence:
- `0x0000: 12 00 00 ea` → `b 0x50` (reset).
- `0x0050..0x00EC`: disable IRQ/cache/MMU, stack `0x13000`, MPIDR core select, mailbox/GIC init, `bl 0x4CC`, `bl 0x4B0`, enable MMU/cache.
- `0x10A0`: `mov r3,#0xF0000000; mov r5,#0xFF; mov r6,#0x100000; ldr r2,[pc,#0x34]` → `0x86278000`; `ldr r4,[pc,#0x24]` → `0x00015C06`; loop `lsr r1,r3,#20; add r1,r2,r1,lsl#2; add r7,r3,r4; str r7,[r1]; add r3,r3,r6` — writes high-half section descriptors into the `0x86278000` table (the low-half table is `0x86270000`).
- `0x10D0` literal `0x86270000` (low-half table base), `0x10E0` literal `0x86278000` (high-half table base), `0x10DC` literal `0x00015C06` (section flags).
- `0x4C4` literal `0x80128000` (core3 mailbox), `0x4C8` literal `0x06280004` (program reset).
- image3’s first 0x200 bytes are byte-identical to `loader3.bin`’s first 0x200; after that, image3 contains inserted blocks and loader3-identical code segments. It is a reorganized/patched loader3 variant, not a distinct “load-only” design.

Unresolved detail: image3’s wrapper at `0xE0` does `bl 0x4CC`, but in the extracted image `0x4CC` is data (`0x7C015200`), not code. The `0x200` prefix in image3 (magic `C9 FF 92 00` + 0x14 B) shifts the loader3 code, so the wrapper must be patched or relocated before execution. The exact patch/relocation is not decoded.

### Confidence

- image3 location/size/SHA and page-table/dispatch literals: **measured + code-derived high**.
- image3 and loader3 are the same loader family: **code-derived high** (identical 0x10A0 builder, vector, MMU code).
- “image3 builds the table”: **code-derived high** for the installed 40 KiB image.
- “image3 loads loader3” / “loader3 runs after image3”: **unresolved / hypothesis**.
- `0x15800` vs `0xD800`: `0xD800` is confirmed by physical-page extraction; `0x15800` is not image3.

### Impact on S5/Luminol

- Do not assume a specific stage owns TTBR0 `0x86270000` at a given PC. Both image3 and loader3 can build it.
- Boot-chain patches must be validated against the **installed page-27 image**, not only `dec/loader3`.
- The 48 KiB loader3 partition is still a valid official artifact, but its role on the installed firmware is not proven. Do not use it to infer the installed boot order.
- The page-27 image is 40 KiB; a 48 KiB read is expected and harmless (padding `FF`).

### Smallest next experiment

QEMU/GDB, read-only:
1. `hbreak` image3 `0x10A0` (page-table loop) and `0x4B0` (MMU setup); boot.
2. `hbreak` loader3 `0x800004CC` and `0x80000330`; boot.
3. Log order and which PCs hit. Trace NAND read calls from image3 and any write to `0x80000000`.
4. Compare the executed bytes at `0x80000000` with `dec/loader3` and with image3’s post-0x200 code.

Success: one of the two orders is observed; if image3 never jumps to `0x80000000`, the installed chain is self-contained image3 and loader3 is an alternate/upgrade artifact.

---

## 5. EXP-10 — postboot LOAD header fields

### Conclusion

The postboot LOAD header is **28 bytes**:

```
+0x00  "LOAD"
+0x04  f1
+0x08  f2
+0x0C  f3
+0x10  f4
+0x14  f5
+0x18  f6
+0x1C  payload (plain Thumb code)
```

Interpretation:

| Field | Meaning | Confidence |
|---|---|---|
| `f3` | destination load base | high |
| `f1` | `f3 + loaded_size` (end of file-backed image) | high |
| `f4` | duplicate of `f1` | high (observed in all three) |
| `f2` | `f1 + BSS/reservation size` (end of zero-filled / reserved range) | medium-high |
| `f5` | source/staging base with the same size | medium |
| `f6` | `f5 + loaded_size` (source end) | medium-high |
| entry | `f3` (payload first byte) | medium; no explicit entry field |

All three postboots satisfy `f1 - f3 == f6 - f5` exactly. The payload at `+0x1C` is valid Thumb code; **there is no compression/decompression step for the first segment.**

### Evidence

Header values:

| Image | f1 | f2 | f3 | f4 | f5 | f6 | f1-f3 | f6-f5 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| postboot1 | `0x0B1CD014` | `0x0B3C5434` | `0x0B147000` | `0x0B1CD014` | `0x075BDE50` | `0x07643E64` | `0x86014` | `0x86014` |
| postboot3 | `0x0B3D4224` | `0x0BFA5B60` | `0x0B3C9000` | `0x0B3D4224` | `0x079EC6C4` | `0x079F78E8` | `0x0B224` | `0x0B224` |
| postboot5 | `0x0C127184` | `0x0C225474` | `0x0C11B000` | `0x0C127184` | `0x07FB3DD0` | `0x07FBFF54` | `0x0C184` | `0x0C184` |

`f2` as BSS/reservation end:
- Static 32-bit values in `[f1, f2)` are numerous: postboot1 3,214, postboot3 1,281, postboot5 698. These are pointers into the zero-initialized/loader-reserved range, not into the file-backed image (`[f3,f1)`).
- No value equals `f2` exactly, consistent with “one past the end”.

`f3` as load base:
- postboot1 payload at `+0x1C` maps to `0x0B147000`; its first `ldr` literals include `0x06F49A88` (program global) and `0x0B14BEA0` (= `f3 + 0x34EA0`, inside its own image range `[f3,f1)`, not `[f1,f2)`).
- Disassembling at base `f3` yields coherent Thumb code and calls into the `0x0A5Cxxxx` / `0x0B5Cxxxx` module space; disassembling at `f5` would not match the self-referential literal.

`f5/f6` as source/staging:
- `f6 - f5` equals `f1 - f3` exactly in all three.
- `f5` lies outside the destination range (`f5 < f3` for all three) and in the `0x075B..0x07FB` RAM band just above the 16 MiB program image.
- Not yet measured: whether `0x075BDE50` actually contains a copy of postboot1 at runtime.

Payload is plain Thumb:
- postboot1 `+0x1C`: `34 4e 86 b0 34 4c 35 4d 05 a9 30 68 …` → `ldr r6,[pc,#0xd0]; sub sp,#0x18; ldr r4,…; ldr r5,…; add r1,sp,#0x14; ldr r0,[r6]; bl …`
- postboot3 `+0x1C`: `b1 f1 b1 bf …` → `b.w …`
- postboot5 `+0x1C`: `01 46 fe 48 08 44 40 78 …` → `mov r1,r0; ldr r0,[pc,#0x3f8]; add r0,r1; ldrb r0,[r0,#1]; …`
- No gzip/zstd/LZ4 magic, no decompressor prologue; the header is followed directly by code.

### Confidence

- Header size/field offsets, `f1-f3 == f6-f5`, `f4==f1`, payload plaintext: **code-derived high**.
- `f2` = BSS/reservation end: **medium-high** (pointer-density argument; no runtime zero-fill trace yet).
- `f5/f6` = source/staging: **medium** (size equality + address band; no runtime dump yet).
- entry=`f3`: **medium** (payload starts at `f3`; no explicit entry field).

### Impact on S5/Luminol

- A postboot patch/loader can parse the first segment without any decompression: copy `[f5,f6)` to `[f3,f1)`, zero `[f1,f2)`, jump `f3`.
- Do not assume `f5` is an entry point; it is a source/staging address with the same size as the loaded image.
- Respect `[f1,f2)` as BSS/reserved; writing there may collide with module globals even if it is not file-backed.
- The “compressed postboot body” hypothesis in `DC_S5_FIRMWARE_KNOWLEDGE_MAP §10` should be rejected for the first segment. Later segments may still be compressed; only the first segment was checked.

### Smallest next experiment

At runtime after postboot1 is loaded:
1. Dump `0x075BDE50..0x07643E64` (f5..f6) and compare with `postboot1.bin[0x1C : 0x1C+0x86014]`.
2. Dump `0x0B147000..0x0B1CD014` (f3..f1) and compare with the same file range.
3. Dump `0x0B1CD014..0x0B3C5434` (f1..f2) and confirm it is zero (or record non-zero owner).

Success: `[f5,f6)` is a byte copy of the payload and `[f3,f1)` matches after relocation; `[f1,f2)` is zero. This confirms f5/f6 and f2 in one 15-minute read-only dump.

---

## 6. EXP-05 — CDU/JPEG descriptor fields around `0x068243C0`

### Conclusion

`0x068243C0` is the CDU JPEG encode entry. `r0` points to a descriptor of at least `0x80` bytes. The fields used by Luminol and the Lumix_Tool reference payload are confirmed by the function body:

| Offset | Type | Meaning | Evidence |
|---:|---|---|---|
| `+0x00` | u32 | channel/format; `0` = NV16 photo encode, `1` = alternate path gated by `+0x5C==1` | `0x068243C6: ldr r0,[r0]`; `cmp #1`; `0x068243D0: ldr r0,[r4,#0x5c]` |
| `+0x04` | u32 | Y plane address | `0x06824430: ldr r0,[r4,#4]`; stored `sp+0x48` |
| `+0x08` | u32 | UV plane address | `0x0682443A: ldr r0,[r4,#8]`; stored `sp+0x4C` |
| `+0x0C` | u32 | alternate Y address (used when `+0x4C==1`) | `0x068244C8: ldr r0,[r4,#0xc]` |
| `+0x10` | u32 | alternate UV address | `0x068244CC: ldr r0,[r4,#0x10]` |
| `+0x14` | u32 | `out_jpeg` / destination; `0x10000000` = playback/decode | `0x0682443E: ldr r0,[r4,#0x14]`; Luminol/ref payload compare `0x10000000` |
| `+0x18` | u8 | 2-bit mode/flags packed into control word bits 16..17 | `0x0682451C: ldrb r1,[r4,#0x18]`; `bfi … #0x10,#2` |
| `+0x1C` | u32 | unknown | not read in first 0x200 B |
| `+0x20` | u32 | width (low 16 bits used) | `0x06824400: ldrh r1,[r4,#0x20]`; `bfi … #0,#0xf` |
| `+0x24` | u32 | height (low 16 bits used) | `0x0682440A: ldrh r1,[r4,#0x24]`; `bfi … #0x10,#0x10` |
| `+0x28` | u32 | Y stride (rounded up to 128) | `0x06824414: ldr r0,[r4,#0x28]; adds #0x7f; lsrs #7` |
| `+0x2C` | u32 | UV stride (rounded up to 128) | `0x06824422: ldr r0,[r4,#0x2c]; adds #0x7f; lsrs #7` |
| `+0x30` | u32 | alternate Y stride | `0x068244D0: ldr r0,[r4,#0x30]` |
| `+0x34` | u32 | alternate UV stride | `0x068244DE: ldr r0,[r4,#0x34]` |
| `+0x38` | u32 | unknown | not in first 0x200 B |
| `+0x3C` | u32 | `packed` / format selector; `0` for planar NV16 | `0x06824466: ldr r0,[r4,#0x3c]`; `0x06824492`; Luminol/ref `p[15]` |
| `+0x40` | u32 | unknown | not in first 0x200 B |
| `+0x44` | u32 | `sampling`; `1` = NV16 4:2:2 in Luminol/ref payload; **not yet seen in the first 0x200 B of `0x068243C0`** | `luminol/mod/feat_lut.c:562`; `playground/.../cdu_lut_fast.c:343` |
| `+0x48` | u32 | unknown / secondary pointer | `0x0682445A: ldr r0,[r4,#0x48]` |
| `+0x4C` | u32 | buffer-select; `1` = use `+0x0C/+0x10` | `0x068244B8: ldr r0,[r4,#0x4c]; cmp #1` |
| `+0x5C` | u32 | gate for `ch==1` alternate path | `0x068243D0` |
| `+0x74` | u32 | extra-plane enable / pointer | `0x06824442: ldr r0,[r4,#0x74]; cbz` |
| `+0x78` | u32 | mode; `1` = special path | `0x0682444A: ldr r0,[r4,#0x78]; cmp #1` |

Luminol’s filter (`luminol/mod/feat_lut.c:553-573`) reads exactly:
`p[0] ch`, `p[1] y_addr`, `p[2] uv_addr`, `p[5] out_jpeg`, `p[8] w`, `p[9] h`, `p[10] y_str`, `p[11] uv_str`, `p[15] packed`, `p[17] sampling`.
The reference payload (`playground/Lumix_Tool/payloads/lut/cdu_lut_fast.c:334-350`) uses the same ten fields and the same `out_jpeg==0x10000000` skip.

Safe for LUT/JPEG hooks:
- Read-only use of the ten fields above is supported by both the firmware body and the reference payload.
- Writing Y/UV buffers is conditionally safe only when `ch==0 && packed==0 && sampling==1 && y_addr/uv_addr >= 0x10000000` and `w>=16 && h>=8 && (w&3)==0`.
- Preserve the descriptor itself; do not write `p[]`.
- Cache clean/invalidate Y/UV ranges before JPEG DMA; the reference payloads use `DCCMVAC`/`DCIMVAC` per line.
- `out_jpeg==0x10000000` is a playback/decode marker; skip it to avoid double-LUT.

Unknown / do not rely on:
- `+0x18` 2-bit flags (color range? chroma siting?);
- `+0x1C`, `+0x38`, `+0x40`, `+0x48`, `+0x50..+0x5B`, `+0x60..+0x73`, `+0x7C`;
- exact meaning of `+0x3C` (“packed”) and `+0x44` (“sampling”); these names come from the reference payload, not from firmware symbols;
- `+0x4C` buffer-select semantics for non-photo paths;
- `+0x74`/`+0x78` alternate-plane/mode semantics.

### Confidence

- The ten Luminol fields: **code-derived high** from both `0x068243C0` and the reference payloads.
- The wider layout table: **code-derived medium**; several offsets are read but their semantics are not named.
- “Safe filter” is **code-derived**, not measured on real RAW/JPEG/thumbnail/playback samples. `EXP-05` original plan still stands.

### Impact on S5/Luminol

- Luminol’s current filter is narrowly but correctly targeted at NV16 photo encode frames; it should not touch playback, thumbnails, or packed formats.
- The biggest correctness risk is not the ten fields but the **unknown buffer-select `+0x4C`** and the **strides**: if a future firmware variant uses `+0x4C==1`, the current code still processes `+0x04/+0x08` rather than `+0x0C/+0x10`. This would LUT the wrong buffer.
- Do not add fields to the filter without a real descriptor matrix.

### Smallest next experiment

Log the full first `0x80` bytes of the descriptor at `0x068243C0` (read-only) for:
1. RAW+FINE single shot,
2. JPEG only,
3. embedded thumbnail encode,
4. playback,
5. 4K/6K photo mode if available.

Success: a 5-row table showing which of `+0x00/+0x18/+0x3C/+0x44/+0x4C/+0x74/+0x78` differ. Timebox 2 h; no writes, no LUT enabled.

---

## 7. Corrections, negatives, unresolved

### 7.1 Correction: flash copy direction in EXP-01

`EXP01_06320000_CONSUMERS.md §2.2` says `0x068321F4` “fills `0x06320400` from `ap=0x40E60000`” and calls `0x06809784` a NAND DMA read. The actual loop in `0x06809784` copies from `r0` (RAM) to `0x40000000+offset` (flash aperture). `0x068099B6` / `0x068098B2` is the read direction. Therefore:

- `0x068321F4` (write dispatcher mode 6) = **write `0x06320400` → NAND `0x20A0000`**.
- `0x06832340` (read dispatcher mode 6) = **read NAND `0x20A0000` → `0x06320400`**.
- The EXP-01 QEMU observation “0 CPU write hits but data appeared” must be explained by a DMA engine or a watchpoint set after the load, not by `0x068321F4` filling the buffer.

The ownership conclusion (history staging, no runtime object-table readers) is unchanged. This correction matters for EXP-06 because it establishes that `0x068324CA` is a save, not a reload.

### 7.2 Negative: eep_act `+0x00/+0x02` are not checksums or A/B selectors

- No CRC/checksum arithmetic on these fields; writers store literal `1`, clear stores `0`.
- `0x06832138` never reads them; it reads `+0x1FC/+0x1FE/+0x3FC/+0x3FE`.
- `0x068C37CE` copies them as opaque payload bytes.
- `0x066BAF64` (clear both) has no direct BL caller; do not assume it is reachable from normal UI.

### 7.3 Negative: no direct CPU writer to `0x06380000+`

- 0 hits for exact literals `0x06380000/0x06390000/0x063A0000/0x063B0000`.
- Only `0x06360000` is referenced, by the write/read dispatchers and one data table.
- No `movw/movt` construction in `0x0636xxxx..0x063Axxxx`.
- The zero could be untouched DDR/BSS; an early memset has not been located. Do not claim “boot memset” without a watchpoint hit.

### 7.4 Negative: first postboot segment is not compressed

- Payload at `+0x1C` is valid Thumb for all three postboots.
- No compression magic or decompressor prologue in the first segment.
- The “compressed body” hypothesis may still apply to later segments/resources; it is rejected only for the first segment.

### 7.5 Unresolved: image3 wrapper relocation

- image3’s `0x200` prefix (`C9 FF 92 00 …`, 0x14 B) shifts the loader3-like code.
- The wrapper’s `bl 0x4CC` lands on data in the extracted file, so the wrapper must be patched or the image relocated before execution.
- This does not affect the conclusion that the image contains the page-table builder; it affects the exact entry path.

### 7.6 Unresolved: eep A/B shadow mirroring for LMCF

- Commit writes B when `0x08AA0952==0xAA`, A otherwise.
- Luminol writes LMCF only at `0x062BA000` (A shadow) and does not mirror to `0x062C0000`.
- Real-camera persistence is reported, but the mechanism is not proven. Measure `0x08AA0952`, both shadows, and both NAND slots before/after commit.

### 7.7 One-paragraph handoff

The three highest-value facts for the next modder are: (1) `eep_act+0/+2` are boolean slot-status flags, not checksums or the A/B selector, and both are normally 1; (2) `0x068324CB` flushes a whole 128 KiB eep_ow page plus history and a 0x50000 zero buffer, and the `0xDF19` sentinel is a **commit precondition** checked against a 198-entry static page-tail table; (3) `0x06380000` is a zero-fill buffer that official Save & Exit unconditionally writes to NAND `0x20E0000`, so it must remain a hard no-write line even though it reads zero. `image3` is a loader3-family stage that builds the `0x86270000`/`0x86278000` tables, not a mere loader; the image3→loader3 handoff is the main boot-chain unknown. The first postboot LOAD segment is plain Thumb, with `f3`=load base, `f1/f4`=load end, `f2`=BSS end, and `f5/f6`=same-size source range.

---

## 8. Prioritized next experiments

| Priority | EXP | Experiment | Why it matters | Cost | Risk | Success criterion |
|---:|---|---|---|---|---|---|
| **P0** | EXP-06 | QEMU private flash + `FLASH_ALLOW_WRITE=1` + `FLASH_SAVE`: log `0x08AA0952`, write LMCF+sentinel, commit, diff NAND `0x1FE0000/0x2000000/0x20A0000/0x20E0000`, reboot from saved image | Proves which eep slot receives LMCF and whether A→B mirroring exists; resolves the last “false persistence” risk | 1–2 h | Low (private copy) | LMCF bytes in exactly one eep slot; status byte predicts slot; survives reboot |
| **P0** | EXP-01b | `hbreak 0x066BAF50/0x066BAF64`; record `r0`, LR, `u16@0x06320000/+2` during service mode + Save & Exit + one eep_act update | Names the two flags and proves whether they are per-slot applied/valid bits | 2 h | Low (read-only) | ≥1 non-boot hit; flag index matches service argument |
| **P1** | EXP-08 | QEMU write watchpoints on `0x06360000/0x06380000` reset→UI; sentinel + Save & Exit; read NAND `0x20E0000`; reboot | Confirms zero origin and proves Save & Exit persistence of any data placed there | 1–2 h | Low | No boot write OR writer PC identified; sentinel appears in NAND only after save |
| **P1** | EXP-09 | `hbreak` image3 `0x10A0/0x4B0` and loader3 `0x800004CC/0x80000330`; log order; trace NAND reads from image3 | Establishes whether image3 is self-contained or loads loader3 | 2 h | Low | One order observed; image3→`0x80000000` either proven or disproven |
| **P2** | EXP-10 | Dump `0x075BDE50..0x07643E64`, `0x0B147000..0x0B1CD014`, `0x0B1CD014..0x0B3C5434` after postboot1 load | Confirms f5/f6 source and f2 BSS range in one read | 30 min | Low | `[f5,f6)` equals payload; `[f3,f1)` equals relocated payload; `[f1,f2)` zero |
| **P2** | EXP-05 | Log full `0x80`-byte CDU descriptor for RAW/JPEG/thumbnail/playback | Validates the ten-field filter and finds `+0x4C/+0x18` semantics | 2 h | Low | 5-row field-difference table; no wrong-buffer case |
| **P3** | EXP-04 E1 | Write watchpoint on `0x08AB0EB4+1`; capture media init writer | Unblocks SDHCI model and removes media-timeout guard | 2 h | Low | Writer PC/LR captured |
| **P3** | EXP-03 real | Real-camera 10 s video canary at `0x8F0E0000/0x8F200000/0x8F700000` | Confirms whether `0x8F0E0000..0x8F1F0000` is safe for SFX during video | 1 h | Medium (real camera) | Canaries unchanged during video |

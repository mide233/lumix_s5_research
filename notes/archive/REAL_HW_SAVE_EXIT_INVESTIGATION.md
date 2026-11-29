# Real-hardware Save & Exit investigation — DC-S5 + Luminol 2.0

Status: investigation note, 2026-11-29. Read-only on firmware/binaries; no source, QEMU,
`official_firmware/`, or `output/decrypted/` changes. One QEMU run used a private
`/tmp/exp_hw_flash.bin` copy (SHA-256 unchanged:
`64a4b904bfe5fc4996d5d9e8b17c085e3f83d15d1d88fd360ea3cf8932892b0b`).

Baseline:
- Camera: Panasonic DC-S5, official V2.90, Luminol Resident SD Modloader Ver.2.0
  (1,382 B stub at `0x06351000`).
- Module under test: `output/luminol/LUMINOL.BIN`, 33,848 B, payload CRC32
  `0xfc7c53f7`, `.text` `0x06374000`, `.bss` `0x0637C3F8..0x0637E083`.
- `program.bin` VA base `0x06280000`; file offset = VA − `0x06280000` unless stated.
- Evidence tags: **[measured]** = observed on hardware or in a QEMU memory dump;
  **[code-derived]** = read from disassembly/bytes; **[hypothesis]** = plausible but
  not proven.

---

## 1. Conclusion (short)

1. **A reboot is not an intentional action of `0x068324CA` / `0x068324CB`.**
   The commit body contains no CPU reset, watchdog kick/reset, PMIC, clock, or
   power-management write. It ends by releasing mutex `0x06F492E0` and returning.
   Its visible callers also do not reset immediately after it. A lower-level
   watchdog/PMIC write in a callee cannot be excluded, but no such path was found.
   **[code-derived, high for the commit body/callers]**
2. **The commit is a heavyweight official save primitive, used by a menu-save state
   machine and by the power/shutdown path — not a lightweight per-row save.**
   The official power-off state machine, in its normal path, calls the *full* save
   sequence `0x068323E6` → `0x06832402` → `0x068324CA` after powering down subsystems.
   Luminol calls only `0x068324CA` from the UI hook, with all features still active.
   This context mismatch is the most important real-hardware difference from QEMU.
   **[code-derived, high for the call graph; hypothesis for the consequence]**
3. **Most likely reboot mechanism: the long blocking eep_ow/NAND/FS commit exceeds a
   watchdog/MCU/heartbeat deadline, or it trips a crash/reset in the storage path.**
   The commit writes ~640 KiB directly (A/B shadow `0x20000` + history `0x30000` +
   zero buffer `0x50000`) plus a second 128 KiB-class postboot5 FS write (~768 KiB
   total), taking mutexes/semaphores and entering a bounded retry loop. QEMU models none of the
   real NAND erase/program timing, power MCU, watchdog, or cache behaviour.
   **[code-derived + hypothesis, medium-high]**
4. **Most likely freeze mechanism: a block/deadlock in the same storage path.**
   The UI task is inside `commit()` and no longer polls the power switch. The
   official power-off task also calls the same commit/mutex, so a power-off request
   during a stuck save also blocks. The RTOS kernel lock at `0x68F8CB4` spins with
   `CPSID i` (interrupts masked) while waiting, which can make the whole camera
   unresponsive until battery removal. **[code-derived for the locks; hypothesis
   for the specific deadlock, medium]**
5. **A reboot can be "acceptable" only if it is an orderly apply-settings reset and
   the settings actually persist.** If the reboot happens on the "Saving..." screen
   and settings are lost, it is a crash/watchdog reset and should be treated as a
   bug. The timing + persistence tests below distinguish the two.
6. **Do not treat QEMU's clean return as proof of correctness.** QEMU NAND writes
   are instantaneous and it has no power MCU/watchdog/PMIC. With
   `PVC03V_FLASH_ALLOW_WRITE` unset, QEMU acknowledges and ignores NAND PROGRAM
   (`qemu/pvc03v.c`), so a test that reads the RAM shadow or only checks a return
   value can pass without any NAND write. Its value here is the confirmed call path
   and A/B selector, not the reset or persistence behaviour.

Immediate safe mode for continued feature testing:
- Enter the Hub → row 6 **Persistence Backend** → set **RAM Only** (`persist_mode=1`)
  at the start of each session, before toggling wallpaper/SFX/spec/LUT. Then
  `BACK`/Save & Exit writes only the 64 B RAM shadow and skips `0x068324CA`.
  Settings are not guaranteed to survive a power cycle, but feature testing can
  continue without NAND commits from the UI.
- Do not press row 7 with NAND persistence until the minimal test T2 below is done.

---

## 2. Exact current code path

`luminol/mod/mod_luminol_menu.c` (current HEAD, verified line numbers):

```
358  } else if (sel == 7 && (edge & BTN_SET)) {
359      render_main_menu(sel, dirty, "Saving to official eep_ow A/B NAND...");
360      int rc = cfg_save_to_eep(&g_cfg, 1);
361      dirty = 0;
362      apply_settings(0);
363      render_main_menu(sel, dirty, rc == 0 ? "Saved to eep_ow! Returning..." : "eep_ow sentinel error!");
364      ui_sleep_ticks(30u);
365      break;
366  }
...
379  /* Re-arm blending before the official menu repaint ... */
382  feat_menu_bg_set_suspended(0);
384  ui_wait_release(BTN_BACK | BTN_SET);
385  ui_sleep_ticks(30u);
386  }
```

Notes:
- The context brief said "official repaint, `ui_sleep_ticks(60)`, then
  `feat_menu_bg_set_suspended(0)`". That is **not** the current file. Current order is
  `set_suspended(0)` → `ui_wait_release()` → `ui_sleep_ticks(30)`, and there is no
  60-tick sleep. This matters: if a reboot happens before the "Saved..." frame is
  visible, it is inside `commit`; if after the official menu is repainted, it is in
  the exit/return/other-task path.
- `cfg_save_to_eep` (`mod_luminol_menu.c:124-142`):
  1. check `u16 @ 0x062BA1FE == 0xDF19`, else return −1;
  2. fill magic/version/size, `save_count++`, CRC32 over `+0x10..+0x3F`;
  3. copy 64 B to `0x062BA000`;
  4. if `commit_nand && persist_mode == 0`, call `0x068324CB` as `void_fn`.
- No `FN_DCACHE_CLEAN` (`0x0640FF3D`) is called around the 64 B write. The official
  writer reads the shadow via CPU loads, so this is not automatically a bug, but it
  is an untested difference from official save code.

---

## 3. `0x068324CA` disassembly and call graph

### 3.1 The function itself

Entry is Thumb `0x068324CA` (even address; the `...CB` in the C header is the
function pointer with the Thumb bit). File offset `0x5B24CA`.

Key sequence:

```
068324ca  push {r4,r5,r6,lr}
068324cc  ldr  r5,=0x06F492E0
068324d0  bl   0x066C23AC          ; mutex get (object 0x06F492E0)
068324d4  ldr  r0,=0x062A0000
068324d6  bl   0x06832250          ; validate 198 page-tail words (table 0x06F0D9D8)
068324da  movs r4,r0
068324dc  bne  0x068324FC          ; invalid A shadow -> log/retry path
...
0683257c  bl   0x06663A5C          ; save timestamp into eep state
06832580  ldr  r6,=0x08AA0950
06832584  ldr  r0,=0x062B5C26
06832586  ldrh r1,[r0]
06832588  cmp  r1,#2
0683258a  blo  0x06832590
0683258c  ldrh r1,[r6,#6]        ; 0x08AA0956 -> 0x062B5C26 (A/B sequence)
0683258e  strh r1,[r0]
06832590  ldrb r0,[r6,#2]        ; 0x08AA0952 = active-slot selector
06832592  cmp  r0,#0xAA
06832594  beq  0x068325BE          ; 0xAA -> write B (r0=1); else write A (r0=0)
06832598  bl   0x068321AE          ; write selected shadow, 0x20000 B
0683259c  movs r0,#6
0683259e  bl   0x068321AE          ; mode 6: history, 0x30000 B from 0x06320400
068325a2  movs r0,#7
068325a4  bl   0x068321AE          ; mode 7: zero buffer, 0x50000 B from 0x06360000
068325a8  bl   0x073113EC          ; postboot5/FS virtual write (see 3.3)
068325ac  bl   0x0683220C          ; eep_act A/B update (modes 4/5, 0x200 each)
068325b0  movs r0,#0
068325b2  strb r0,[r6]            ; clear busy byte
068325b4  ldr  r0,[r5]
068325b8  pop.w {r4,r5,r6,lr}
068325bc  b.w  0x066C2558          ; mutex put
```

There is **no reset, watchdog, PMIC, clock, or power write** in this function. The
only "side effects" are the NAND writes, the postboot5 FS call, and the eep_act
update. The `0x068324FC` branch (invalid A shadow) decrements a retry counter at
`0x062B5C10`, logs code `0x2B000002`, then also goes to the postboot5 call and
unlock. So even the failure path does not reset. **[code-derived, high]**

The write dispatcher `0x068321AE` maps:
- mode 0: A shadow `0x062A0000` → NAND `0x1FE0000` (`0x20000`);
- mode 1: B shadow `0x062C0000` → NAND `0x2000000` (`0x20000`);
- mode 6: `history` `0x06320400` → NAND `0x20A0000` (`0x30000`);
- mode 7: zero buffer `0x06360000` → NAND `0x20E0000` (`0x50000`);
- modes 2–5: `eep_act`/other small writes (`0x200`).
`0x06809784` is the byte-copy RAM→flash-aperture `0x40000000` routine. It is a
CPU copy through the flash aperture, not a 64 B LMCF-only write.

### 3.2 Visible callers

| Caller | Context | What follows commit | Reset? |
|---|---|---|---|
| `0x0647502C` | official menu-save state machine | sets saved byte, `0x0681DDB2` (async 0x1E000 write, likely `menu_save`), common epilogue | none visible **[code-derived]** |
| `0x066BFF1E` | power/shutdown state machine | `0x066BFF0C` `0x068323E6` (modes 2/3), `0x066BFF10` `0x06832402` (modes 0/1/6/7 + postboot5), then `0x068324CA`; afterwards `0x644DE9A`, `0x6728C10`, `0x66AD5DC`, back to power task | no CPU reset; ends in normal power path **[code-derived]** |
| `0x0682342A` | eep reload/update path | `0x06475148` status read, optional event `0x66C1982(0x6009)`, `0x6832AB2` flag set | no direct reset **[code-derived]** |

`0x06832402` is a second, fuller save function (`0x06832402..0x06832460`): it writes
modes 0, 1, 6, 7, calls `0x073113EC` and `0x0683220C`, then unlocks. It is called by
the same power path at `0x066BFF10`, i.e. the official shutdown saves **both** A and
B shadows and then does the selected-slot commit. `0x068324CA` is therefore a
heavyweight save primitive used by both the menu-save state machine and the
shutdown path; the shutdown path calls the fuller sequence around it.
**[code-derived, high]**

The official power path also calls `0x675DB34(3)`, `0x675DB34(4)`,
`0x675DB34(0)` before the save block. The exact semantics of `0x675DB34` were not
fully decoded, but the sequence is a power-management/shutdown sequence, not a UI
render path. Luminol calls the commit with media/UI/audio/SD features still active.
**[code-derived for the calls; hypothesis for the subsystem effect]**

### 3.3 The postboot5 call at `0x073113EC` is real, and is not a reset

`0x073113EC` is not in `program.bin`; it is a **runtime veneer table** in RAM at
physical `0x073113EC`. The table is visible in the real RAM dump
`output/s5_postboot_ram.bin` (base `0x07267000`, offset `0xAA3EC`) and in QEMU:

```
073113ec  b.w 0x07F0F496     ; postboot5 staging
073113f0  b.w 0x06824028
073113f4  b.w 0x0682e2ec
...
07311298  b.w 0x07915170     ; postboot3 staging
```

QEMU confirmed the same bytes at `0x073113EC`. The first entry resolves to
`0x07F0F496` in postboot5 (`postboot5.bin` offset `0x8496`), which loads
`r0 = 0x06809785` (the program flash-write function with Thumb bit) and branches to
`0x07F0F360` (`postboot5.bin` offset `0x8360`). That function:
- uses postboot5's own buffer around `0x0C12B580` (not Luminol memory);
- calls `0x07F110C0` with a 0x20000-byte request;
- `0x07F110C0` has a bounded retry loop: `movw sl,#0xEA60`, step `0x190`, calls
  `0x07775380/0x07775388` (postboot3 staging service) and `0x07311C94/0x07311924/0x07311CA8`;
- on completion returns through `0x07F0F492` and pops.

This is a **second storage/FS write path**, not a reset. It is another place where a
real NAND can block for a long time; QEMU completes it instantly. **[code-derived;
QEMU-confirmed veneer, measured]**

### 3.4 Reset search

- No `NVIC_SystemReset` constants (`0xE000ED0C`, `0x05FA0004`) occur anywhere in
  `program.bin`. **[code-derived, high]**
- Those constants appear in `usbcharge.bin` (the charging/sub-MCU image), not in
  `program.bin`; their role in the sub-MCU was not decoded. `usbcharge` is a
  different CPU and is not called by `0x068324CA`. A stray data hit in `hm_d_nw.bin`
  is not code. **[code-derived]**
- No write to the syscon/clock block `0x7F038000` or to the power GPIO
  `0x7F081000` occurs in the commit function. **[code-derived]**
- Therefore a main-CPU software reset is not the mechanism. If the camera reboots,
  it is an **external watchdog/MCU reset, a storage-path crash, or a separate power
  task** (possibly the official post-save apply/reset flow). The exact source is
  **unproven**. **[hypothesis]**

### 3.5 A/B selector: QEMU measurement and real-hardware caveat

QEMU at the UI point of the private run (no write) showed at `0x08AA0950`:

```
08AA0950: 00 00 bb ff aa 00 01 00 ...
          +0  +1  +2  +3  +4  +5  +6
```

- selector `[0x08AA0952] = 0xBB` → `0x068324CA` writes **A** (`0x062A0000`).
- status `[0x08AA0954] = 0xAA`; sequence `[0x08AA0956] = 0x0001`.
- This matches the code branch. The load path `0x06832276` sets `0xAA` when A is
  chosen and `0xBB` when B is chosen; the commit writes B for `0xAA` and A for
  `0xBB`. So QEMU's `0xBB` means B is the chosen/active slot and the commit writes
  A. Luminol wrote LMCF into A, so the QEMU persistence test is valid for this
  state. **[measured, QEMU]**

On the user's camera the selector may differ. If it is `0xAA` (A active), commit
writes B, Luminol's A-only LMCF is **not** written to NAND, and settings will not
persist. That is a persistence bug, not a reboot cause. The test matrix must record
persistence. **[code-derived for the branch; real selector unmeasured]**

The commit validation checks 198 fixed page-tail words, including page 208 sentinel
`0xDF19` at `0x062BA1FE`; it does not checksum the 64 B LMCF area. So writing LMCF
does not by itself fail validation. **[code-derived]**

However, Luminol's own guard only checks the single sentinel at `0x062BA1FE`. If any
**other** page-tail word in the 198-entry table is wrong, `0x06832250` returns 0,
`0x068324CA` branches to `0x068324FC` and **skips the A/B shadow writes** while still
writing history/zero and calling postboot5. Luminol's `rc` remains 0, so the UI still
shows "Saved to eep_ow! Returning...". The result is silent non-persistence, not a
reboot, but it is an important false-success mode to check. **[code-derived]**

---

## 4. Real-hardware call sequence and where a reset/deadlock can originate

Sequence when the user presses SET on row 7:

1. UI task renders "Saving to official eep_ow A/B NAND...".
2. `cfg_save_to_eep(&g_cfg,1)`:
   - sentinel check `0x062BA1FE == 0xDF19`;
   - 64 B write to `0x062BA000` (RAM shadow);
   - `0x068324CA`.
3. `0x068324CA`:
   - `0x066C23AC` get mutex `0x06F492E0`;
   - `0x06832250` validate A shadow (198 tail words);
   - timestamp `0x06663A5C`;
   - select A/B from `0x08AA0952`;
   - `0x068321AE` write selected shadow `0x20000` (via `0x06809784`, flash aperture,
     NAND mutex `0x11C` / semaphore 8 / `0x64074B2`/`0x640758C`);
   - write history `0x30000`;
   - write zero buffer `0x50000` from `0x06360000`;
   - `0x073113EC` → postboot5 FS write (`0x07F0F496` → `0x07F0F360` →
     `0x07F110C0` retry loop, postboot3 staging service);
   - `0x0683220C` eep_act update (modes 4/5, `0x200` each);
   - clear busy byte, release mutex.
4. Back in Luminol: dirty=0, `apply_settings(0)`, render "Saved...", `ui_sleep_ticks(30)`,
   break.
5. After loop: `feat_menu_bg_set_suspended(0)`, `ui_wait_release`,
   `ui_sleep_ticks(30)`, return to official menu.

Where a reset/deadlock can originate:

| Point | Mechanism | Evidence |
|---|---|---|
| `0x066C23AC` mutex `0x06F492E0` | held across the whole ~640 KiB+ commit. The official power-off path also calls the same commit, so a power-off request during a save blocks on this mutex. | **[code-derived high]** |
| `0x06809784` / `0x64074B2` | NAND lock `0x11C`/semaphore 8 taken for the operation, plus per-512 B `0x64074B2`/`0x640758C` busy/timeout loops. If the NAND controller or FTL is busy, this blocks the UI task. | **[code-derived high]** |
| `0x07F110C0` | second 128 KiB-class FS write with a `0xEA60`/`0x190` retry loop. Real NAND erase/program can make this long; QEMU is instant. | **[code-derived medium-high]** |
| RTOS kernel lock `0x68F8CB4` | uses `mrs/cpsid i` + `ldrex/strex`; a waiter spins with IRQs masked. If the lock owner is stuck on another core, the whole system can appear dead. | **[code-derived high for the primitive; hypothesis for the deadlock]** |
| UI task starvation | no frame updates during commit; the power switch is only polled by the UI loop. If the power task also needs the storage mutex, the switch does nothing. | **[hypothesis, medium-high]** |
| power/dram_sleep path | official power-off calls `0x63C883C` → `0x63C88A6` (dram_sleep on power-lever off). A stuck commit during shutdown can leave the camera in a failed sleep/power state. | **[code-derived for the path; hypothesis for the failure]** |
| zero buffer source | `0x06360000..0x063B0000` includes Luminol `.text/.bss` (`0x06374000..0x0637E083`). The commit writes this to NAND `0x20E0000`; a later boot mode-7 read can load it back to `0x06360000`. | **[code-derived high]** |
| 64 B shadow write | if A is the active slot (`0x08AA0952==0xAA`), Luminol writes 64 B into the live A settings page. If official code later checksums/consumes that page, a reset or reload is possible. | **[hypothesis, low-medium; T1 isolates it]** |
| A/B selector | if `0x08AA0952 == 0xAA`, commit writes B; Luminol only wrote A. LMCF does not persist. Not a reset, but a false-persistence failure. | **[code-derived]** |
| cache | no DCCMVAC before the 64 B write. The official writer is a CPU copy, so this is lower risk, but cache behaviour is not modelled in QEMU. | **[hypothesis, low-medium]** |
| stack | deep commit/postboot5 call chain runs on the UI task stack; stack size/usage on real hardware is unmeasured. | **[hypothesis, low-medium]** |

Important official-path difference: the official power task calls `0x068323E6` and
`0x06832402` **before** `0x068324CA`, and powers down subsystems first. Luminol calls
only `0x068324CA`, with wallpaper/SFX/LUT/SD still active. This is the most likely
reason the same code is stable on QEMU and unstable on hardware. **[code-derived
high for the difference; hypothesis for causality]**

---

## 5. Ranked hypotheses

| Rank | Hypothesis | Why | Evidence grade | How to falsify |
|---:|---|---|---|---|
| 1 | **Long blocking eep/NAND/FS commit in the UI task triggers a watchdog/MCU reset (reboot) or a spinlock deadlock (freeze).** | ~640 KiB direct NAND writes + postboot5 128 KiB FS write + mutexes + `cpsid i` spinlock; official path quiesces subsystems first; QEMU has no watchdog/timing. | code-derived high + hypothesis medium-high | RAM-only save (T1) should not reboot; minimal NAND save (T2) timing/persistence. |
| 2 | **Shared eep/NAND lock contention with the official power-off task; power switch unresponsive.** | power path calls the same commit/mutex; freeze symptom; `0x68F8CB4` spins with IRQs masked. | code-derived high + hypothesis medium | Do not press power during save; after "Saved" wait 5 s then power. If power works, contention is timing-dependent. |
| 3 | **A/B selector writes the inactive slot; LMCF persistence fails; camera recovery/reset on invalid slot.** | Luminol writes only A; commit writes B when `0x08AA0952==0xAA`; QEMU is `0xBB`, real unknown. | code-derived high for branch; real state unmeasured | T2 persistence check; if settings lost, selector/mirror issue. |
| 4 | **Zero-page contamination: commit writes Luminol `.text/.bss` to NAND `0x20E0000`; next boot mode-7 loads it into `0x06360000`.** | source range includes module; mode-7 read exists; boot order/effect unmeasured. | code-derived high; impact hypothesis medium | QEMU reboot from saved flash; real: after reboot enter Hub and navigate; watch for corruption. |
| 5 | **Stack overflow / cache coherency in the deep commit path.** | deep call chain on UI stack; no DCCMVAC; QEMU no cache/stack pressure. | hypothesis low-medium | Hardware-only; add stack canary/cache clean in a test build. |
| 6 | **Feature hook (wallpaper/SFX/LUT/SD) holds a resource the commit needs.** | features active in Luminol, not in official shutdown; QEMU passes with features. | hypothesis low-medium | T3 feature isolation; T4 SD removed. |
| 7 | **Low battery / AC power droop during NAND write.** | NAND program current; user report; no measurement. | hypothesis low | T6 power source; record battery level. |

The **freeze vs reboot** distinction is likely a race: if the external watchdog fires,
the camera reboots; if the CPU is in a masked-interrupt spinlock or the power MCU is
also blocked, it hangs and only battery removal recovers. A previous interrupted
commit can also leave the eep mutex or NAND FTL state inconsistent, making the next
save more likely to freeze. This is consistent with the "small chance" report, but it
is **not proven**.

### 5.1 Intentional apply-settings reset vs crash/watchdog reset

| Observation | Orderly apply-settings reset | Crash / watchdog reset |
|---|---|---|
| "Saved to eep_ow! Returning..." visible | yes | no, or only briefly |
| Official menu visible before reset | usually yes | usually no |
| Settings persist after reboot | **yes** | no / partial / defaults |
| Reset timing | consistent, repeatable | variable; worse with features/SD/battery |
| Freeze possible | rare | yes, especially power switch dead |
| Boot logo / clock | normal boot; clock may be preserved | normal or recovery; clock may reset |

If T2 shows "Saved..." + official menu + persisted settings, the reboot is at least
**orderly** and may be acceptable as an apply-settings reset (still document it).
If T2 shows reset on "Saving..." and lost settings, treat it as a **crash/watchdog
reset** and do not accept it.

---

## 6. Safe test matrix (user can run while testing other features)

### 6.0 Rules

- Use a **fully charged battery or AC/USB power**. Do not test on a low battery.
- Back up the SD card; keep a known-good stock boot path (SD removed / Q.MENU held).
- **One NAND save per boot.** Do not immediately repeat a save after a reboot.
- Each NAND save writes ~640 KiB+; do not loop saves for stress until the cause is
  understood (wear + freeze risk).
- **Do not repeatedly pull the battery.** If a freeze occurs: wait 60 s for a possible
  watchdog reset; then hold the power switch 10 s; only then remove the battery once.
- Do not remove/insert the SD card during a save or while the access lamp is on.
- Record video of the screen (60 fps if possible) for every NAND save; a still photo
  is not enough to see whether "Saved..." appeared before the reset.
- Stop immediately on: freeze >30 s, repeated boot loop, corrupted screen, "please
  turn off and on" dialog, heat/smell, or two anomalies in the same test.

### 6.1 T0 — control: exit without commit

1. Cold boot, enter Hub.
2. Do not toggle anything. Press **BACK** (dirty=0, no auto-save) → official menu.
3. Expected: no reboot, no freeze.
4. Record: time to return, screen correctness.

Purpose: proves the hook entry/exit/repaint path is stable without eep.

### 6.2 T1 — RAM-only save (highest-value safe test)

1. Enter Hub.
2. Row 6 **Persistence Backend** → set **RAM Only** (`persist_mode=1`).
3. Row 7 **Save & Exit** → SET.
4. Expected: "Saved to eep_ow! Returning..." (RAM only), official menu, **no reboot**.
5. Power-cycle normally and record whether the setting persists. RAM-only does not
   call `0x068324CA`, but the official power-off path may still commit the shadow;
   persistence here is informative, not guaranteed either way.
6. If a reboot or freeze still occurs: the commit is **not** the (only) cause;
   suspect the UI exit/repaint/hook, the 64 B shadow write, or another task.

Record: status text, time, reboot yes/no, settings after power cycle.

### 6.3 T2 — minimal NAND save (core diagnostic)

1. Cold boot. Enter Hub.
2. Turn **off** all features: Wallpaper off, SFX off, Spec Unlock off, LUT off.
   Set **Focus Beep Mute = 1** (a known non-default marker) so persistence is
   visible. Use a minimal/empty `LUMINOL/` asset folder if convenient.
3. Row 6 **Persistence Backend** → **NAND** (`persist_mode=0`).
4. Start video. Row 7 **Save & Exit** → SET.
5. Observe and record:
   - Did "Saving to official eep_ow A/B NAND..." appear? For how long?
   - Did "Saved to eep_ow! Returning..." appear?
   - Did the official menu appear before the reset?
   - Time from SET to reboot/menu; boot logo or black screen; any sound/click.
6. After the camera is back (or after a normal power cycle), enter Hub and check:
   - Persistence Backend still NAND?
   - Focus Beep setting still as set?
   - Wallpaper/SFX/LUT states?
   - If a diagnostic screen shows `save_count`, record it.
7. If settings persist → the NAND write completed before the reset. If not → reset
   happened before/during the write, the selector wrote the other slot, or the
   official 198-tail validation failed and skipped the A/B shadow write.
8. **Stop after one save.** Do not repeat until the result is understood.

This single test separates "orderly apply-settings reboot" (settings persist, "Saved"
seen) from "crash/watchdog reset" (settings lost, reset on "Saving...").

### 6.4 T3 — one feature at a time

For each feature, cold boot, set NAND, enable exactly one feature, Save & Exit once:

| ID | Feature | Assets | Watch for |
|---|---|---|---|
| T3a | Wallpaper | `LUMINOL/MENU_BG.JPG` | DMP/FB, menu corruption, reset timing |
| T3b | Custom SFX | one `LUMINOL/SFX/00.WAV` | audio/DMA, click/pop, reset |
| T3c | Spec Unlocker | none | patch application, Live View, reset |
| T3d | LUT Direct | one `LUMINOL/LUT/SET1.CUBE` | JPEG path, playback, reset |

- One feature per boot. If a feature reboots/freezes, stop; do not test the rest
  until recovered. If all four behave the same, the common commit/exit path is the
  cause, not a feature.
- To keep testing other features safely between NAND tests, return to **RAM Only**.

### 6.5 T4 — SD inserted vs removed

1. Cold boot with SD inserted but **no** `LUMINOL/` assets; enter Hub, NAND, minimal
   save. Record.
2. Cold boot, enter official menu, **remove SD** (only after boot, not during a
   write), enter Hub if the module is already resident, NAND minimal save. Record.
3. Expected: if the reboot disappears with SD removed, the SD driver/lock is
   involved; if it persists, SD is not required for the reset.
4. Do not remove SD during a save. If the module cannot be entered without SD, skip
   this test.

### 6.6 T5 — one save vs repeated saves

Only after a save that did **not** reboot/freeze:

1. Wait 30 s at the official menu.
2. Enter Hub again, NAND, Save & Exit a second time.
3. Observe. If the second save freezes/reboots but the first did not, a stale
   lock/A-B state or NAND FTL state is likely.
4. **Stop after two saves.** If the first save rebooted, do not run this test.

### 6.7 T6 — power source and battery

Repeat the T2 minimal NAND save:
- on AC/USB power (if supported), battery inserted and charged;
- on a freshly charged battery alone;
- record battery level (menu or battery icon) before each run.

If the reboot only happens on battery, suspect power droop/PMIC. If only on AC,
suspect USB/grounding. Do not test with a low battery.

### 6.8 T7 — timing / screen observation

For each NAND save, record a 60 fps video and note:
- timestamp of SET, first "Saving..." frame, first "Saved..." frame, first black
  frame, boot logo, official menu;
- whether the backlight turns off, whether the lens retracts, whether the SD lamp
  blinks, whether the power LED is on/blinking, and whether the screen is frozen on
  the last frame or black;
- whether the clock/time is preserved after the reboot (warm reset) or reset to
  default (cold/power loss);
- whether the camera shows an error dialog before the reset.

This distinguishes:
- reset **before** "Saved..." → inside commit (crash/watchdog);
- reset **after** "Saved..." but before official menu → exit/repaint/other task;
- reset **after** official menu → delayed power/apply task.

### 6.9 T8 — persistence check

After every reboot, enter Hub and check one visible setting (Focus Beep Mute is the
simplest; Wallpaper/SFX/LUT if enabled). Record:
- persisted / reverted / defaults / menu corruption;
- `save_count` if visible;
- whether the camera boots to the official menu normally or shows a recovery dialog.

If the reboot is an intentional apply-settings reset, settings must persist. If they
do not, treat the reboot as a crash.

### 6.10 T9 — recovery (only if needed)

1. Freeze: wait 60 s; if no reset, hold power 10 s; if still no, remove the battery
   **once**, wait 10 s, reinsert.
2. Boot with **Q.MENU held** (skip Luminol) or with **SD removed**; confirm the
   official camera works.
3. If the camera boot-loops, remove SD and use the official V2.90 recovery path; do
   not reflash NAND as part of this investigation.
4. Record the exact recovery steps and whether settings survived.

### 6.11 T10 — optional official control

If the official menu has **"Save preferred settings"** (the string exists in
`osdover.bin`), run it once with a benign change and observe whether the camera
reboots. This is the closest stock control for "does an official eep save reboot?"
If stock does not reboot, Luminol's reboot is a bug/context mismatch. If stock does
reboot, an intentional apply-settings reset is plausible. Do not run this if the
camera is already unstable.

### 6.12 What to record (copy into the test log)

```
Test ID:
Date/time:
Camera body ver: V2.90   Luminol BIN CRC32: 0xfc7c53f7
SD: inserted/removed, FS, capacity, assets present
Power: battery % / AC / USB
Config: persist_mode, focus beep, wallpaper, SFX, spec, LUT
Last 3 actions:
Status text seen: Saving / Saved / error / none
Time SET -> reset/menu:
Screen before reset: official menu / Saving / black / error
Boot logo: yes/no   Clock preserved: yes/no
Settings after reboot: persisted / reverted / defaults
Freeze: duration, power switch response, recovery method
Video/photo file names:
Notes:
```

---

## 7. Patch options (not applied; assess before coding)

| Option | Change | Fixes | Risk | Testability |
|---|---|---|---|---|
| **A. RAM-only default / defer commit** | Save & Exit writes the 64 B shadow and skips `0x068324CA`; rely on the official power-off save (`0x06832402`/`0x068324CA`) to persist. | Removes the UI-context NAND commit; should eliminate reboot/freeze if commit is the cause. | Settings lost on battery pull; A/B selector may still write the other slot; official power path must actually save the shadow. | High: run feature tests for hours with RAM Only; then normal power-off persistence. **Recommended first.** |
| **B. Quiesce before commit** | Before commit: `feat_menu_bg_set_suspended(1)`, stop SFX, disable LUT hooks, wait for DMP/SD idle; commit; re-arm. | Reduces DMP/audio/SD contention; may avoid the real-hardware-specific block. | Medium: still a long NAND write in the UI task; does not fix NAND/FS timing. | High: QEMU ordering + real T2/T3. |
| **C. Defer commit to a worker/idle task** | Set a flag in Save & Exit; return to the official menu; a low-priority task calls commit after quiesce. | Moves the blocking I/O out of the UI task; closest to official context. | Medium-high: need a safe task/hook; wrong context can crash. | Medium: QEMU can check ordering; real hardware required. |
| **D. Cache clean** | `FN_DCACHE_CLEAN(0x062BA000, 64)` (and maybe the A shadow) before commit. | Stale-cache persistence issues. | Low; official writer is CPU copy, so may be a no-op. | Hardware-only; QEMU no cache. |
| **E. Mirror A→B** | Copy the 64 B LMCF to `0x062C0000 + 0x1A000` if `0x08AA0952 == 0xAA`; or write both shadows. | Persistence when A is active. | Low; must preserve B sentinel/page tails. | QEMU write-enabled flash; real persistence. |
| **F. Use the full official save sequence** | Call `0x068323E6` + `0x06832402` + `0x068324CA` like the power path. | Matches official shutdown save. | High: more NAND writes, longer block; may worsen freeze. Not recommended before T1/T2. | QEMU + real, risky. |
| **G. Reduce commit scope** | Write only mode 0/1, skip history/zero/postboot5. | Less NAND traffic. | High: bypasses official FTL/journal; may corrupt; not official. | Not recommended. |
| **H. Add delay/feed watchdog** | Sleep/yield or kick a watchdog around commit. | Masks timing. | Unknown watchdog; can hide a hang; not a root fix. | Only after reset source is known. |
| **I. Disable commit when a feature is active** | If wallpaper/SFX/LUT/spec active, force RAM-only. | Avoids feature contention. | Low, but poor UX; settings not persisted. | High: T3 with RAM-only. |

Recommended sequence if coding: **A** (immediate safe default) → **D/E** (low-risk
persistence fixes) → **B** (quiesce) → **C** (proper worker) only if commit must stay.

---

## 8. Open questions

1. Does the reboot happen **before** or **after** the "Saved to eep_ow! Returning..."
   frame? (Video/T7.)
2. Do the settings **persist** after the reboot? (T2/T8. If not, crash/watchdog; if
   yes, possible orderly apply-settings reset.)
3. What is the real camera's `0x08AA0952` selector at boot? QEMU is `0xBB`; real is
   unmeasured. This determines whether LMCF reaches NAND.
4. What is the actual reset source? No reset code in `program.bin`; candidates are a
   sub-MCU/BUSB watchdog, a PMIC/power event, or a storage-path crash. No boot-reason
   register/log interface is known.
5. Is the freeze a mutex/spinlock deadlock or a NAND busy-wait? A hardware debugger
   or UART trace would be needed; not available in this investigation.
6. Does the zero-page contamination (`NAND 0x20E0000` ← Luminol `.text/.bss`) affect
   the next boot? QEMU reboot from a saved private flash can check the load, but not
   the real boot order.
7. Does the official "Save preferred settings" reboot? (T10 control.)
8. Does the camera's normal power-off after a RAM-only save persist LMCF? (T1 + T8.)
9. Is the UI task allowed to sleep/block inside the `OnlineManual_Enter` hook on real
   hardware? The official save state machine is a separate task; the hook is UI.

---

## 9. Evidence ledger / files

Measured:
- User report: Save & Exit → camera reboot; small chance of full freeze; power switch
  unresponsive; battery removal recovers.
- `output/luminol/LUMINOL.BIN`: 33,848 B; payload CRC32 `0xfc7c53f7`; `.text`
  `0x06374000`; `.bss` `0x0637C3F8..0x0637E083`.
- QEMU private flash run: `0x08AA0950 = 00 00 bb ff aa 00 01 00`; selector
  `0x08AA0952 = 0xBB`; veneer at `0x073113EC` = `b.w 0x07F0F496`, `b.w 0x06824028`, …
- QEMU flash SHA-256 unchanged; no write-enabled run used for this note.
  Reproducer:
  ```
  cp output/qemu/flash_full.bin /tmp/exp_hw_flash.bin
  python3 tools/s5_qemu_run.py --tag exphw --seconds 45 \
    --env PVC03V_FLASH=/tmp/exp_hw_flash.bin \
    --pmem 0x07310000:0x20000:veneer.bin \
    --pmem 0x08AA0000:0x1000:eepstate.bin
  ```
- `output/s5_postboot_ram.bin` base `0x07267000`: veneer table at offset `0xAA3EC`.

Code-derived:
- `0x068324CA` full disassembly: no reset; mutex `0x06F492E0`; validation
  `0x06832250`; writes modes 0/1/6/7; postboot5 call `0x073113EC`; eep_act update
  `0x0683220C`; unlock `0x066C2558`.
- `0x068321AE` mode table; `0x06809784` RAM→`0x40000000` flash copy; NAND lock
  `0x11C`/semaphore 8/`0x64074B2`/`0x640758C`.
- `0x06832402` second full save; power path `0x066BFF0C/10/1E` calls
  `0x068323E6`/`0x06832402`/`0x068324CA`; `0x0647502C` menu-save caller;
  `0x0682342A` eep update caller.
- `0x073113EC` → `0x07F0F496` → `0x07F0F360` → `0x07F110C0` retry loop
  (`0xEA60`/`0x190`), postboot3 `0x07775380/388`.
- Kernel lock `0x68F8CB4`: `mrs`/`cpsid i`/`ldrex`/`strex`.
- No `0xE000ED0C`/`0x05FA0004` in `program.bin`; `usbcharge.bin` (sub-MCU) contains
  those constants, but it is not the commit path. A stray data hit in `hm_d_nw.bin` is
  not code.
- `0x06360000..0x063B0000` source includes Luminol `.text/.bss`; commit writes it to
  NAND `0x20E0000`; mode-7 read exists.

Hypothesis:
- External watchdog/MCU reset, storage-path crash, or power-task apply reset.
- Mutex/spinlock deadlock or NAND busy-wait causing the freeze.
- A/B selector mismatch / zero-page contamination / stack/cache effects.

Relevant notes:
- `notes/EXP_FOLLOWUPS_2026-11-29.md` §2 (EXP-06 commit/write path), §3 (zero buffer).
- `notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md` §4, §14.
- `notes/LUMINOL_STABILITY_PLAYBOOK.md` §4 (Save & Exit lifecycle).
- `notes/REAL_HARDWARE_TEST_PLAN_2026-11-29.md` (general real-hardware plan).

---

## 10. Bottom line for the user

- **Expected?** No intentional reset was found in the commit or its callers. The
  commit is the official heavyweight eep save (also used by the power/shutdown path);
  a reboot is either an external watchdog/MCU reset, a storage-path crash, or a
  separate power-task apply reset. Treat it as a bug until T2 shows an orderly
  "Saved..." + persistence + official menu before the reset.
- **Top freeze hypotheses:** (1) long blocking NAND/FS commit in the UI task with a
  kernel spinlock/mutex held; (2) contention with the official power-off commit on
  the same eep mutex; (3) NAND/FTL state left inconsistent by an interrupted save.
- **Three most important tests:** T1 RAM-only save (no commit), T2 minimal NAND save
  with timing + persistence, and T3 one-feature-at-a-time (or T5 second save) to
  separate commit vs feature vs repeat-save effects.
- **Safest way to keep testing features now:** set Persistence Backend to **RAM
  Only** before toggling features; avoid row 7 NAND saves until T1/T2 are done.

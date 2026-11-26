# LUMIX DC-S5 QEMU bring-up — handoff (2026-11-26)

## Goal
Run the official LUMIX DC-S5 firmware end-to-end in the local QEMU machine `pvc03v`,
with display/OSD output, as a base for testing custom firmware. Acceptance used in
this project: non-empty OSD Plane A (`0x8DC00000`) captured through
`./qemu/screen.py`. All camera-side work is read-only service-mode RAM diagnostics.

## Current state (all verified)

### Working
- Official chain `loader1 -> loader2 -> image3 -> program` reaches the RTOS.
- RTOS NAND probe and the resource staging stages pass; the UI initialises.
- ~259 RTOS threads are alive; ~49 of them run from the runtime-loaded UI banks
  (`0x07700000..0x08000000`). `AVIO_ChangeVFmt` completes.
- QEMU model bring-up: per-core GIC distributor aliases/proxies, SP804 IRQ pulse
  shaper, media RAM, SRAM, sysctl, tick descriptor + forced `0x11C` dispatch,
  channel-abort / resource-service / console / service-wait / module-init skips,
  and the LCD VD event shim (`pvc03v_lcd_vd_shim`, default on).
- **Official OSD rendering proven**: resource file L=4 (blocks 220/221, loaded at
  `0x0633E700`) contains the factory display self-test at flat `0x06372000`. It
  fills OSD planes `0x8DC00000` / `0x8DF00000` with the official test pattern and
  raises the handshake word at `0x8F7F1000` (D1 -> D2 -> D3).
  `PVC03V_OSD_SELFTEST=1` runs it through the guest CPU without GDB, on the first
  iteration of the AVIO poll thread (`0x06483060`) via a trampoline at
  `0x06350400`; the original instructions are restored on the D1 handshake.
  Result: plane A = `0xFF0000FF` pattern + a white block, magic `0xD3D3D3D3`,
  screenshot `output/qemu/osd_final.png` (raw PPM
  `output/qemu/osd_final.ppm`, plane dump `output/qemu/osd_final_planeA.bin`).
  Reproduce: `tools/s5_qemu_run.py --tag final --seconds 45
  --env PVC03V_OSD_SELFTEST=1` (UART 5696 B, stderr 0, rc 0).
  `./qemu/screen.py` / QMP screendump captures the model's OSD scanout correctly.
  This is the official factory display self-test, not the camera's normal UI.

### Still open (normal UI content)
- In a normal boot the official UI never writes the OSD planes; plane A stays
  untouched. The UI programs a command-based display/video engine once and then
  stays event-driven and static (no RAM page changes over 20 s).
- The engine is written through registers based at `0x7C168000` (`0x10D0..0x10EC`),
  with command lists at `0x0E00A800` / `0x0E08A800` and target `0x0E0CA800`
  (inside plane B). QEMU maps `0x7C000000..0x7C400000` as plain sysctl RAM, so the
  engine never renders. Nobody polls engine status.
- The real VD/engine interrupt layer (`0x0648FDD8`, `0x0648FE52`) has zero static
  or RAM references anywhere; it is probe-gated and never registered in QEMU.
  The VD shim reproduces only its guest-visible state walk.
- The firmware's real key/event input path is not the model's test key controller
  at `0x7F03F000` (that is a test-only invention). The real path goes through the
  sub-MCU mailbox channels `0x7F030000` / `0x7F031000` / `0x7F032000`
  (`0x0659ED98`), which QEMU does not model, so QMP key injection cannot drive
  the UI.
- A synthetic MENU event injected through the system event handler `0x0647994C`
  (id=11, param=0x4000, one-shot trampoline from the AVIO poll thread) ran
  without faults but produced no OSD writes — the id/param mapping or the
  expected consumer state is still unknown.
- No live-view sensor frames and no lens/sensor status, so the UI may legitimately
  choose a black screen; this needs confirmation against the real camera.

## Key facts / addresses
- OSD planes: A `0x8DC00000`, B `0x8DF00000` (1024x720, stride 4096, pixels
  `[A,B,G,R]`). Model scans out plane A.
- Engine registers: base `0x7C168000` (pointer at `0x08AB4F18`);
  `0x10D0` enable/status, `0x10D4` list1 address, `0x10DC` list1 length words,
  `0x10E0` kick, `0x10E4` list2 address, `0x10EC` list2 length.
- Factory OSD test: entry flat `0x06372000`, plane literals at `0x0637209C`.
- AVIO vfmt flag group B `0x06F4972C`; group A `0x06F49724`; handlers:
  `0x0646d4aa` wait ids, `0x0646d3d6` set/trigger, `0x0646d5e8` ChangeVFmt.
- LCD seq state `0x08A9C7E8+0x10` (needs 2), handler `0x0647DCF6` (8->1, 9->2),
  master `0x08AB4860` (+0x2C state, +0x30 handler).
- RTOS: TCB base `0x8DFE890`, size `0x144`, magic `0x54485244`, SP at +8.
- Sub-MCU param reader `0x0659ED98`, cache `0x08C9A198`, valid table `0x06F48DC4`.
- Resource file L=4 = blocks 220/221; L=59 holds a UI pointer table that also
  contains the two plane bases.

## Run / build
- Build: `cd tools_re/qemu-build && ninja qemu-system-arm`; mirror the model to
  `qemu/pvc03v.c` after editing (both copies must stay identical).
- Baseline: `tools/s5_qemu_run.py --tag <tag> --seconds 40`.
- OSD self-test: add `--env PVC03V_OSD_SELFTEST=1`; screenshot at
  `/tmp/s5_<tag>.png`.
- Env: `PVC03V_BOOT=loader1`, `PVC03V_FLASH=output/qemu/flash_full.bin`,
  `PVC03V_TICKLE_11C=1`, and the five `PVC03V_SKIP_*` bring-up switches (set by
  the driver). `PVC03V_LCD_VD_SHIM=0` disables the VD shim;
  `PVC03V_OSD_SENTINEL=1` fills the planes with 0xA5/0x5A for observation.

## Constraints
- Never modify `official_firmware/` or `output/decrypted/`; changes go into the
  emulator model (`qemu/pvc03v.c` + live copy). Generated flash copies may carry
  clearly marked bring-up shims only.
- Camera work is read-only; no flash writes. One camera; recovery is battery pull.
- Commit locally only, never push; no large binaries in git (`output/` ignored).

## Next steps
1. OSD milestone (official firmware drawing non-empty graphics into plane A) is
   met by the factory self-test. If the camera's normal UI is required instead,
   continue below.
2. Find the normal UI's screen-composition trigger: the UI banks hold a data table
   (resource L=59) with the plane bases; trace its consumers to the render code and
   the event/message that starts composition.
3. Model the display engine or the VD/engine interrupt (status register + periodic
   IRQ) so the UI's programmed lists execute; alternatively implement a minimal
   executor for the two known command lists.
4. Model the sub-MCU mailbox enough to inject key events (or call the system event
   handler `0x8647994C` with the right id/param) so the UI can be driven.
5. Compare against the real camera when it is back in service mode: read
   `0x8DC00000`, `0x8DF00000`, `0x8E0CA800`, `0x7C1690D0` to see what the real UI
   uses (a first attempt failed: `04da:2370` was not present).

## Durable learnings
- Emulated DMA into guest RAM needs D-cache invalidation on the destination plus a
  short completion delay; the read primitive can return before the DMA lands.
- Do not reset USB while the target CPU is in a long read; it can trigger a camera
  watchdog. Wait, then do one read.
- RAM payloads are lost on target reset; re-enter service mode and re-push.
- QEMU HMP `cpu N` over QMP does not switch CPUs; use GDB for per-core state.
- `pmemsave` across the per-core GIC proxy windows (`0x70002000+i*0x8000`)
  segfaults QEMU; avoid those windows.
- objdump on a raw binary prints halfword encodings; real VA = file offset +
  `0x06280000` for `program.bin`, Thumb pointers have bit0 set.

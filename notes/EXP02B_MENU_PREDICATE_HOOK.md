# EXP-02B — Menu predicate and hook lifecycle (S5 V2.90 / Luminol, QEMU)

> Date: 2026-11-29  
> Scope: follow-up to `notes/EXP02_PAGE_COMPOSITOR_FB.md`. Changed only
> `luminol/mod/feat_menu_bg.c`; added this note. No commit/push. Did not modify
> `official_firmware/`, `output/decrypted/`, `qemu/pvc03v.c`, `tools/` test
> infrastructure, or the canonical test scripts. All QEMU runs used fresh
> private `/tmp` flash copies; `PVC03V_FLASH_ALLOW_WRITE` was never set.

---

## 0. Result

| Question | Answer | Evidence |
|---|---|---|
| Can the reported `g_swap_blend_ok=1` / `no=6` imbalance be reproduced? | **Yes, but it was not a failure on the real main menu.** That run had opened the dark `版本显示` submenu, which carries the page marker `page+0x74/+0x7C == 0xFF010101` but neither LUMIX blue rule. The old strict predicate correctly rejected its displayed buffer. The old `no` counter also incremented unconditionally on every marker-positive call, so the ratio overstated rejections. | 【实测】forced run: marker true, displayed buffer `(500,56)=(1,1,1)`, `(117,100)=(17,17,17)`, mask `0x0`; `g_swap_blend_ok=1`, `no=6`. |
| What actually lost wallpaper on a real menu frame? | **The dark-pixel part of the predicate was self-invalidating.** On a partially repainted frame, `(820,24)` still held the previous wallpaper `(20,28,70)` while `(60,355)` was freshly black `(1,1,1)`; mask was `0xE`, the old strict check required `0xF`, so the frame was skipped and the screen mean fell to 30.67. | 【实测】old build, real main menu, one compositor call: entry/post mask `0xE`, `g_dbg_strict_pre_fail=1`, no blend, screen mean 30.67. |
| What else could write the wrong buffer? | The `0x0728A3B8` present hook blended **before** the page swap. At that point `surf+0x0E` already names the next compositor target, not necessarily the buffer being presented; in the forced run it selected A while B was displayed, and A was tinted twice (`51,0,0` = two 35 % red applications). | 【实测】old build: `g_present_blend_ok=1`, `g_swap_hits=2` vs `g_swap_blend_ok=1`, A `(820,24)=(51,0,0)`, displayed B black. |
| Does the new lifecycle fix it? | **Yes in QEMU.** Final build: all menu-compositor calls were blended (`ok == calls`, `no == 0`), D-pad frames kept the wallpaper, Live View stayed clean, and a forced red wallpaper was applied exactly once per frame (`32,0,0`, never `51,0,0`). | 【实测】§4 tables; private runs `final3`, `final4`, `final5`. |
| Does canonical Phase 5 still pass? | **Yes, 2/2 fresh-flash runs after the final rebuild.** Phase 6 also passed once. | 【实测】§5. |

Build under test: `LUMINOL.BIN` **33,848 B**, CRC32 **`0xfc7c53f7`**,
`__bss_end = 0x0637E083` (< `0x06380000`, margin 7,885 B), zero compiler
warnings (`-Wall -Wextra -Werror`), `make doctor` 24 PASS / 0 FAIL.

---

## 1. Reproduction setup

Private driver: `/tmp/exp02b_wall.py` (not part of the repo, does not touch the
canonical Phase 5 test).

It boots `pvc03v`, stages a baseline JPEG through the existing QEMU descriptor
at `0x8F300080`, loads `output/luminol/LUMINOL.BIN`, opens the official menu,
enters Luminol Control Center, loads the photo, sets 35 %, saves to `eep_ow`,
then captures both DMP framebuffers and the screen after every step.

The canonical navigation sequence is reused:
`backspace`/`a` -> Live View, `ret` x N -> official menu, `down` until the
yellow Luminol bar at `(650,520)`, `ret` -> Control Center,
`down` to Menu Wallpaper -> `ret`, 3x `down` + `ret` (Reload), 2x `up` + 2x
`right` (opacity 35 %), `esc`, 6x `down`, `ret` (Save & Exit).

Two private variants were used:

- normal lifecycle (`final3`, `final4`): exactly the sequence above;
- forced probe (`final5` and the pre-change `diag2`): after Save & Exit, write
  a constant red word `0x5A0000FF` into `0x8F400000` and re-force
  `g_bg_enabled=1, g_bg_ready=1, g_bg_suspended=0, g_bg_opacity_idx=2,
  g_bg_mode=0`, then press D-pad keys. This is a mechanism probe, not a
  product path.

Telemetry read through `arm-none-eabi-nm` (no hard-coded BSS addresses):
`g_swap_calls`, `g_swap_blend_ok/no`, `g_swap_nonmenu`, `g_swap_idx`,
`g_swap_page74/7c`, `g_swap_p1/p2`, `g_swap_blue`, plus the `g_dbg_*` fields
below.

Full-frame evidence: QMP `pmemsave` of both 3 MiB FBs + `screendump`, compared
at a 13-pixel grid.

### 1.1 Diagnostic fields added (kept, low risk)

| Field | Meaning |
|---|---|
| `g_dbg_entry_idx` / `g_dbg_post_idx` | `surf+0x0E` before / after `orig()` |
| `g_dbg_entry_fb` | target FB PA from the entry index |
| `g_dbg_entry_mask` | menu mask of that FB before `orig()` |
| `g_dbg_post_mask` / `g_dbg_finish_mask` | mask after `orig()` / after `vgFinish()` |
| `g_dbg_idx_diff` | entry index != post index count |
| `g_dbg_comp_calls` | menu-marker compositor calls |
| `g_dbg_pred_fail` | marker true but blue-line predicate failed |
| `g_swap_nonmenu` | compositor calls without the page marker |

Mask bits: `bit0` dark (880,22), `bit1` dark (60,355), `bit2` header blue,
`bit3` sidebar blue. **Acceptance is `bits 2|3`; bits 0|1 only choose full vs
fill-only blending.**

`g_dbg_idx_diff` was **0 in every menu run**, before and after the change. The
entry/post index was stable in QEMU; the old failure was not an index flip.

---

## 2. Failing-check statistics (before)

### 2.1 Forced run that reproduced `ok=1 / no=6`

The menu actually opened on the `版本显示` submenu:

- page marker `p74/p7c = 0xFF010101` -> true;
- displayed FB B: `(500,56)=(1,1,1)` (no header rule),
  `(117,100)=(17,17,17)` (no sidebar rule) -> mask `0x0`;
- FB A (not displayed) held the blue rules but no dark pixels -> mask `0xC`;
- telemetry: `g_swap_calls=6`, `g_swap_blend_ok=1`, `g_swap_blend_no=6`,
  `g_present_blend_ok=1`, `g_swap_hits=2`;
- FB A `(820,24)=(51,0,0)` = red blended twice; displayed B `(1,1,1)` =
  unblended.

Two independent facts came out of this:

1. the page marker alone is **not** a main-menu test (dark submenus match);
2. the old present hook selected A while B was on screen and double-tinted A.

### 2.2 Real main menu, partially repainted frame (the actual bug)

Old build, after the menu had a wallpaper, one D-pad redraw:

| Check | Value |
|---|---|
| page marker / surface match | pass |
| target FB | A (`0x0DA0A800`) |
| entry mask / post mask | `0xE` / `0xE` |
| `(820,24)` | `(20,28,70)` — stale wallpaper, not dark |
| `(60,355)` | `(1,1,1)` — freshly repainted |
| header/sidebar blue | present (bits 2+3) |
| old strict result | **fail** (requires both dark bits) |
| action | no `vgFinish()`, no blend, `no++` |
| screen mean | **30.67** (wallpaper lost) |

This is the reliability failure: the official compositor does not always
repaint both probe points, so a valid menu frame can have one stale wallpaper
sample. The predicate then rejects the very frame that needs the blend.

### 2.3 Counter semantics made the ratio misleading

Old code did `g_swap_blend_no++` unconditionally in the pre-composite block for
every marker-positive call, and `g_swap_blend_ok++` later if the post-check
passed. Therefore a perfectly blended frame contributed **both** one `ok` and
one `no`. In the normal old-build run the counters were `calls=5, ok=5, no=5`.
The reported `1/6` was therefore a mix of a wrong page, correct predicate
rejections, and unconditional `no` increments.

---

## 3. Code change

File: `luminol/mod/feat_menu_bg.c` (only product file changed).

### 3.1 Predicate

- Replaced `is_official_main_menu_frame()` / `is_opaque_dark_bg()` /
  `is_official_main_menu_frame_strict()` with one `menu_frame_mask()`
  (`:751`).
- Acceptance now requires:
  - `page+0x74 == 0xFF010101 || page+0x7C == 0xFF010101`;
  - `page+0x2C == surface` (already implied by using `page+0x2C`);
  - **header blue AND sidebar blue** in the actual target FB after drain
    (`mask & 0xC == 0xC`).
- The dark bits are no longer required. They only select the blend path:
  both dark -> normal mode; otherwise -> fill-only.

### 3.2 Ordering and target buffer

- Capture `surf+0x0E` and the FB PA **before** `orig()` (`:905`).
- Call `orig()`.
- Call `vgFinish()` unconditionally for a marker-positive call, then sample.
  The old code sampled first and only called `vgFinish()` if the pre-drain
  sample passed.
- Blend into the **entry** target, never the post-call re-read (`:967`).

### 3.3 Exactly-once / no double tint

`composite_menu_wallpaper_fb_core(fb_nc, fill_only)` (`:792`):

- fresh frame (`mask & 3 == 3`): existing mode 0/1 blend, unchanged visuals;
- partial/stale frame: only pixels with `max(R,G,B) <= 8` are filled; panels,
  text, and already-tinted pixels are left untouched.

This makes repeated D-pad frames and partially repainted buffers idempotent
without needing a per-pixel bitmap. A fully black wallpaper can still be
applied again (visually harmless), as before.

### 3.4 Present hook and settle window

- `luminol_menu_present_hook()` is now a pure pass-through (`:879`). The BL
  site `0x0728A3B8` stays patched (Phase 5 asserts 5/5 patched sites), but it
  no longer writes a future back buffer.
- Removed the 125 ms `g_settle_until` gate and the unused
  `g_bg_skip_next`/`g_timer_freq`/`bg_now()` machinery.
  Reason: after the present hook became pass-through, canonical p5_8d failed
  once with `mean=26.71`, `swap_hits=0`, `bg_flags=010100` — the only post-exit
  menu composition fell inside the settle window and was skipped. The new
  predicate is specific enough to reject Live View/CC/transition frames
  without a time gate.

### 3.5 Telemetry semantics after the change

| Counter | New meaning |
|---|---|
| `g_swap_calls` | menu-marker compositor calls (eligible, not suspended) |
| `g_swap_nonmenu` | compositor calls without the menu page marker |
| `g_swap_blend_ok` | wallpaper actually written |
| `g_swap_blend_no` | marker-positive call rejected (invalid FB or missing blue rules) |
| `g_swap_skip` | retained for telemetry compatibility, no longer incremented |
| `g_swap_p1/p2` | pre-blend samples of the target FB |
| `g_swap_blue` | 0..2 blue rules present after drain |

Note for readers of older notes: `g_swap_blend_no` no longer counts every
menu call. `g_present_blend_ok/no`, `g_swap_ap*/bp*`, `g_settle_until`,
`g_timer_freq`, and `g_bg_skip_next` were removed.

---

## 4. Before / after evidence

### 4.1 Private wallpaper-focused runs (final build, fresh `/tmp` flash)

| Run | p5_8d mean | top(820,24) | side(60,355) | p5_9 means | menu calls / ok / no | pred fail | Live View |
|---|---:|---|---|---|---:|---:|---|
| `final3` | 61.68 | (20,28,70) | (19,15,34) | 64.53, 62.59, 64.53, 62.59 | 5 / 5 / 0 | 0 | (22,25,30) |
| `final4` | 64.53 | (20,28,70) | (19,15,34) | 64.53, 62.59, 64.53, 62.59 | 5 / 5 / 0 | 0 | (22,25,30) |

Every menu-compositor call in both runs had `entry_mask == post_mask ==
finish_mask == 0xF`, `g_dbg_idx_diff=0`, `g_swap_blue=2`; `g_swap_nonmenu=2`
after returning to Live View, and no blend counter moved there.

### 4.2 Forced red wallpaper on the real main menu (`final5`)

After replacing the BG buffer with constant red and forcing the flags:

- one new compositor call (B target), `ok=1`, `no=0`;
- B `(820,24)=(60,355)=(650,520)=(32,0,0)` — exactly one 35 % red application
  over black (`90*90/256 ≈ 32`);
- old forced build produced `(51,0,0)` on A (two applications);
- no red on Live View after `backspace`; Live View center `(22,25,30)`.

### 4.3 Canonical Phase 5 (fresh `/tmp/p5_verify/flash_full.bin` each run)

| Run | p5_8d mean | top / side | p5_9 | swap_hits | Live View |
|---|---:|---|---|---:|---|
| 1 | 61.68 | (20,28,70) / (19,15,34) | wallpaper visible | 1 | (22,25,30) |
| 2 | 64.53 | (20,28,70) / (19,15,34) | wallpaper visible | 2 | (22,25,30) |

Both runs reached `ALL 4 PHASE 5 FEATURES + PERSISTENCE + ZERO-BLEED VERIFIED`,
EEP CRC `0x430de7e5`, sentinel `0xDF19`.

Phase 6 (`tools/luminol_phase6_lut_qemu_test.py`) passed once after the same
rebuild: `PHASE6_LUT_TEST_PASS`, hook restored to `e92d 43f0`, playback
`d013`.

---

## 5. Remaining risks / unverified

1. **Real hardware is unverified.** QEMU has no D-cache/DMP contention model.
   The blend writes through the uncached `0x8...` alias, but no explicit
   `DCCMVAC` is issued per frame. The existing load-time data clean is
   unchanged. 【未验证】
2. **`fill_only` threshold is a heuristic.** It fills only `max(R,G,B) <= 8`.
   Very dark photo pixels can still be blended twice; very dark UI panels on a
   partial frame stay unblended. Visual only; no functional failure observed.
3. **Blue-line coordinates are V2.90-specific.** A future menu layout/theme
   change could make the predicate reject real menu frames. The page marker
   plus both rules were stable in every QEMU run here.
4. **Menu layers without the page marker are skipped.** All observed menu
   compositor calls carried `0xFF010101`; if a future second-page/highlight
   layer does not, it will not be blended. 【推测】
5. **QEMU timing.** Save & Exit can occasionally take longer than the
   canonical fixed wait; one private attempt captured `g_bg_suspended=1` and
   mean 26.71. The canonical test itself passed 2/2 after the settle removal,
   but the harness remains timing-sensitive. No canonical assertion or key
   sequence was changed.
6. **One canonical failure occurred during development** with the
   present-hook-pass-through + settle build (`p5_8d=26.71`, `swap_hits=0`);
   removing the settle gate fixed it and the next two canonical runs passed.
7. **Phase 6 does not exercise the wallpaper path.** It passed, so no obvious
   interaction, but it is not a wallpaper regression test.
8. **Duplicate `g_hook_installed` symbol** exists in the module ELF
   (`feat_menu_bg.c` and `feat_lut.c` both define a file-static symbol with the
   same name). `guest_state.json` resolves the later one, so its reported value
   can be 0 even when the menu hook installed. Pre-existing, not touched here.
9. **`0x0728962E` (second compositor site)** was still never hit in these menu
   runs; the new hook handles it identically, but that path is unexercised.
   【未验证】

---

## 6. Artifacts

- `/tmp/exp02b_wall.py` — private wallpaper-focused driver (normal/forced).
- `/tmp/exp02b/final3_*`, `final4_*`, `final5_*` — screenshots + FB A/B dumps.
- `/tmp/exp02b_final3.log`, `final4.log`, `final5.log` — full telemetry.
- `/tmp/p5_run2.log`, `/tmp/p5_run3.log` — canonical Phase 5 runs.
- `/tmp/p6_run1.log` — canonical Phase 6 run.
- `/tmp/p5_verify/guest/guest_state.json` — final canonical guest snapshot.
- Build: `output/luminol/LUMINOL.BIN` (33,848 B, CRC `0xfc7c53f7`),
  `output/luminol/mod_luminol_menu.elf` (`__bss_end=0x0637E083`).

No commit or push was made.

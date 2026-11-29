# EXP-02 — Page compositor and framebuffer ownership (S5 V2.90 / Luminol, QEMU)

> Date: 2026-11-29  
> Scope: **read-only** QEMU experiment. No product source, `official_firmware/`, `output/decrypted/`, `qemu/pvc03v.c`, or Phase 5/6 code was modified. Only a private `/tmp` flash copy was used; the only runtime guest-RAM writes were FB test pixels, module BSS test flags, and the wallpaper scratch buffer used by the forced-flag run.  
> Host/QEMU: `tools_re/qemu-build/qemu-system-arm`, `-M pvc03v -smp 4`, official V2.90 `output/decrypted/program.bin` for the official-path runs; Luminol build `output/luminol/program_v20_luminol.bin` + `output/luminol/LUMINOL.BIN` for the module run.  
> Unique endpoints: QMP `/tmp/exp02.qmp`, SVC `/tmp/exp02.svc`, GDB `127.0.0.1:12402`.  
> Private flash: `/tmp/exp02/flash_full.bin`, copied unconditionally from `output/qemu/flash_full.bin`; SHA-256 before and after all runs: `64a4b904bfe5fc4996d5d9e8b17c085e3f83d15d1d88fd360ea3cf8932892b0b` (unchanged). `PVC03V_FLASH_ALLOW_WRITE` was never set.

---

## 0. Conclusion

| Question | Answer | Evidence |
|---|---|---|
| Does `surf+0x0E` predict the next consumed framebuffer? | **Yes for the page-compositor path, with a precise meaning**: the value read at `0x072890D8` entry is the index of the buffer that the compositor targets and that becomes the scanned-out buffer after the page flip. `0` → FB A (`0x0DA0A800`), `1` → FB B (`0x0DD0A800`). It is a **back/target index**, not a "current front buffer" flag; it does not change on no-op redraws. | 【实测】3/3 compositor hits matched the changed/displayed FB; 5/5 marker cycles showed the target buffer's markers on screen. §3, §4. |
| Is a post-`vgFinish()` blend visible? | **Yes.** Writes made after the compositor returned (`0x072895FC`), after the DMP drain (`0x06508346`), and after the Luminol `vgFinish()` path all landed in the FB that the screen later showed. The module's post-`vgFinish` blend was also visibly rendered (red tint) in the forced-flag run. | 【实测】markers at `0x072895FC` and `0x06508346` survived and appeared in `screendump`; module telemetry `g_swap_blend_ok=1`. §4, §5. |
| Is a pre-composite blend overwritten? | **Not wholesale by the DMP background fill.** The full-viewport opaque page fill (`0xFF010101` for the menu) is already queued/executed **before** the `0x072890D8` foreground compositor; 6×6 test patches at sidebar/header/item/background all survived a redraw. The `0x072890D8` foreground repaints glyph/text strokes and some foreground bars; the four probed background/panel regions were not repainted. A pre-blend would be overdrawn on the glyph strokes, and (more importantly) it would **cover the already-composed menu panels**, because it is a full-screen CPU write. The blanket statement "pre-composite is erased by DMP" is not supported at this hook site. | 【实测】patches survived; 【代码推导】`0x072890D8` is foreground, `0x0728A3AC`/earlier is background; 【推测】the disabled pre-composite branch failed for coverage/ordering, not wholesale overwrite. §4. |

**Practical one-liner:** read `surf+0x0E` at the hook entry, blend into that FB **after** `orig()` + `vgFinish()`, and make sure both A and B are processed before they become front; the FB write itself is reliable, the fragile part is the menu predicate/lifecycle.

---

## 1. Method

### 1.1 Boot and navigation

```bash
cp /work/output/qemu/flash_full.bin /tmp/exp02/flash_full.bin   # unconditional private copy
env \
  PVC03V_BOOT=loader1 \
  PVC03V_FLASH=/tmp/exp02/flash_full.bin \
  PVC03V_TICKLE_11C=1 PVC03V_SKIP_MEDIA_INIT=1 PVC03V_SKIP_RES_SVC=1 \
  PVC03V_SKIP_PARK=1 PVC03V_SKIP_CONSOLE=1 PVC03V_SKIP_SVC_WAIT=1 \
  PVC03V_SVC=1 PVC03V_DMP_TRACE=1 PVC03V_KEY_TRACE=1 \
  /work/tools_re/qemu-build/qemu-system-arm \
    -M pvc03v -smp 4 \
    -kernel /work/output/decrypted/loader1.bin \
    -device loader,file=/work/output/decrypted/program.bin,addr=0x86280000 \
    -chardev socket,id=pvc03v-svc,path=/tmp/exp02.svc,server=on,wait=off \
    -display none -serial none -monitor none \
    -qmp unix:/tmp/exp02.qmp,server=on,wait=off \
    -gdb tcp:127.0.0.1:12402
```

Official-path runs used `program.bin`; the module run used
`output/luminol/program_v20_luminol.bin` (the Luminol build with the stub at
`0x06351000`), then loaded `LUMINOL.BIN` through the SVC + GDB path.

Navigation was the same sequence used by the existing menu tests: wait ~22 s,
dismiss the time-zone wizard (`backspace`), enter playback/live view (`a`),
then press `ret` until the sidebar pixel `(60,355)` is black. In the successful
official runs the menu opened after 1–4 `ret` presses.

**QEMU media-timeout note (blocker encountered):** the first attempt spent too
long before collecting data and hit the known QEMU-only media timeout at
≈100 s; `screendump` became the 5-color "请关闭相机，然后重新打开" dialog
(mean 4.99). All successful official-path runs completed in <60 s. The module
run staged the QEMU second-factor magic at `0x8F300080` and passed
`drive=0xFF`, so the module's media guard was eligible to install; the run
finished in <40 s, so the timeout path itself was not exercised. This is the
same failure recorded in `LUMINOL_LESSONS_LEARNED.md` §1.1/§3.6.

### 1.2 GDB attach recipe (and the quirk we hit)

Recommended sequence, used in the successful marker run:

1. Reach the menu (or attach early; the breakpoints are UI-only).
2. QMP `stop`.
3. GDB `target remote 127.0.0.1:12402`, set breakpoints, then a **top-level**
   `continue` (not `gdb.execute("continue")` inside a Python block).
4. QMP `query-status` should become `running`; otherwise QMP `cont`.
5. Drive keys with QMP; use `pmemsave`/`screendump` while the guest runs.
6. At the end, delete breakpoints / detach before terminating.

Quirk 【实测】: if GDB attaches while QEMU is already running, `continue` can
print `Cannot execute this command while the target is running`. The
breakpoints may still hit, but if GDB then exits without removing them, the UI
thread can freeze at a leftover BKPT (symptom: key events arrive, DMP trace
stops). The safe pattern is QMP `stop` → attach → `continue` → verify
`query-status == running`.

### 1.3 What was recorded

At each hit:

- `r0` = page object (observed `0x0B352DE8` in every menu hit).
- `[page+0x2C]` = surface object (`0x0B352D38`).
- `[page+0x74]`, `[page+0x7C]` = menu background markers
  (`0xFF010101` on the official main menu).
- `[surf+0x0E]` = u16 rotation/target index.
- `[surf+0x10]`, `[surf+0x14]` = fixed FB pointers (B, A).
- `[surf+0x0C]` = `0x1000` in all menu hits (not the index).
- Six sample pixels from both FB A and FB B.

Full FB snapshots were taken with QMP `pmemsave` (3 MiB each); the screenshot
was compared against both FBs at a 13-pixel grid. A match of 3700/3700 means
the FB and the screen are pixel-identical at every sample.

---

## 2. What `0x072890D8` actually does

【代码推导】Disassembly of the runtime-loaded UI overlay (dumped from guest
`0x07280000..0x072C0000`):

- Entry `0x072890D8` (Thumb `0x072890D9`) pushes `r4-r11,lr`, then reads
  `r5 = page` and `r0 = [page+0x2C]` (the surface).
- It reads `[page+0x28]` (u16, 0 in the menu), `[surf+0x0C]` (u16, `0x1000`),
  and loops over `r2` layers, calling `0x0728A354` and then `0x06495C9C`
  (DMP submit) with `r0` = layer/mode, `r1` = layer value, `r2` = offset,
  `r3` = `surf+0x0C`.
- **It does not read `surf+0x0E` itself.** 【推测】The index is consumed upstream
  (page-update wrapper `0x0728A3AC` or the DMP submit path) before this
  function is entered. At the hook site the field is already the target index.
  【实测】The entry value selects the FB that becomes the screen.
- The two hooked call sites are inside the same outer page-update function:
  - `0x072895E4` calls `0x0728A3AC` (page-update wrapper; this is where the
    full-page background/panel fill is queued).
  - `0x072895F8` calls `0x072890D8` (foreground compositor).
  - `0x0728962E` is a second, conditional compositor call.
  In the official menu path only `0x072895F8` was hit; `0x0728962E` was never
  hit 【实测】. The second call is conditional on the layer mask at
  `0x07289600` (`r4 = (r5 >> 8) & 0xFF; if (r4 == 1) ...`).

【代码推导】`vgFinish` chain: `0x065D92CA` (`push {r4,lr}`) → `0x065DAAB4`
(EGL/OpenVG context lookup) → `0x06505AAE` (with `r4=0x11`) → `0x0650592E`
(a synchronous submit/wait wrapper that builds a message and calls
`0x064FF608`). This is consistent with `vgFinish()` blocking until the DMP
job batch is drained; QEMU has no cache model but does model the DMP IRQ.

---

## 3. Hit table (official V2.90 path)

Page/surface were identical at every hit:

| Field | Value |
|---|---|
| `page` | `0x0B352DE8` |
| `[page+0x2C]` (surf) | `0x0B352D38` |
| `[page+0x74]` / `[page+0x7C]` | `0xFF010101` / `0xFF010101` |
| `[surf+0x0C]` | `0x1000` |
| `[surf+0x0E]` | `0` or `1` (see table) |
| `[surf+0x10]` (B) | `0x0DD0A800` |
| `[surf+0x14]` (A) | `0x0DA0A800` |

Key sequence in the successful run: `down, down, up, up, down`. The
compositor was hit only on the three presses that changed the target index.
`idx before` is the SVC read after the previous step; `COMP idx` is the value
read by GDB at `0x072890D8` entry.

| # | Key | idx before | COMP idx | FB changed this step | Screen match | Interpretation |
|---:|---|---:|---:|---|---|---|
| 0 | `down` | 0 | — (no hit) | none | A: 3700/3700 | no page flip; UI ignored/consumed the key without a compose |
| 1 | `down` | 0 | **1** | B: 608,207 px changed | B: 3700/3700 | flip A→B; compositor targeted B and B became front |
| 2 | `up` | 1 | **0** | A: 0 px changed (already held the "up" state) | A: 3700/3700 | flip B→A; compositor ran on A but the cached content was already correct |
| 3 | `up` | 0 | — (no hit) | none | A: 3700/3700 | no flip |
| 4 | `down` | 0 | **1** | B: 0 px changed (already held the "down" state) | B: 3700/3700 | flip A→B; cached content reused |

Observations 【实测】:

- `surf+0x0E` is **not** a front-buffer flag. It changes only when the UI
  switches target buffers. When it does not change (steps 0/3), there is no
  compositor call and no screen change.
- The value read *before* a key press can be the old value; the toggle happens
  during page handling, before the compositor. In step 1 the pre-key read was
  0, but the compositor entry saw 1 and wrote B. Read the field inside the
  hook (at compositor entry), not from a cached copy.
- When it does change, the compositor entry value selects the FB that becomes
  the screen. This held 3/3 for compositor hits; 5/5 marker cycles showed the
  target buffer's markers on screen.
- The compositor can run and still change zero pixels (steps 2/4) because the
  target FB already contains that page state. A wallpaper hook that only
  looks for pixel changes would miss these flips; a hook on the compositor
  call still sees them.
- Both FBs are 1024×768×4, contiguous (`A + 0x300000 = B`), pixel format
  `word = (R<<24)|(G<<16)|(B<<8)|A`; visible viewport 960×640, stride 1024.
  This matches the earlier Phase 5 read-only note.

---

## 4. Marker/ordering experiment

To test overwrite order without touching product code, 6×6 test patches were
written into guest FB RAM with GDB at three points:

- **PRE**: entry of `0x072890D8`, before the foreground compositor body
  (this is where a pre-composite blend at the `0x072895F8` hook would land).
- **RET**: `0x072895FC`, immediately after the compositor returns.
- **WAIT**: `0x06508346`, the UI wait immediately after `eglSwapBuffers`
  (DMP has drained and the frame is presented).

Each point wrote a distinct color to the FB selected by `surf+0x0E` and a
control color to the other FB. The patches were 6×6 pixels, well away from
text. After the next redraw, the screen and both FBs were dumped.

| Point | Probe (x,y) | Color (word) | Survived in target FB? | Visible on screen? |
|---|---|---|---:|---:|
| PRE | sidebar (60,355) | `0x00FF00FF` green | yes | yes |
| PRE | item (300,450) | `0xFFFF00FF` yellow | yes | yes |
| PRE | header (820,24) | `0x00FFFFFF` cyan | yes | yes |
| PRE | background (300,600) | `0xFF00FFFF` magenta | yes | yes |
| RET | item (60,500) | `0x0000FFFF` blue | yes | yes |
| RET | background (300,620) | `0xFFFFFFFF` white | yes | yes |
| WAIT | center (500,300) | `0xFF8000FF` orange | yes | yes |
| WAIT | center (600,300) | `0xFF00FFFF` pink | yes | yes |

Control 【实测】: the same colors written to the *other* FB were not visible on
screen; the screen matched the index-selected FB. This confirms the scanout
follows `surf+0x0E` for these frames, not a fixed buffer.

### 4.1 What this says about pre-composite

The QEMU DMP trace shows a full-viewport opaque fill into the target FB
before the foreground compositor jobs, e.g.:

```
strip fb=0x0dd0a800 clip=0..767 x=0..1023 edges=2
  geom=(0.0,128.0)-(960.0,768.0) paint=8 solid=0xff010101 ... blend=0
```

followed by foreground text/panel jobs such as:

```
strip fb=0x0dd0a800 clip=128..159 x=736..939 edges=6538
  geom=(739.9,143.4)-(930.7,192.2) paint=8 solid=0xff010101 ... blend=1
strip fb=0x0dd0a800 clip=0..767 x=0..1023 edges=2
  geom=(218.0,138.0)-(224.0,715.0) paint=8 solid=0xff963200 ... blend=0
```

【实测】The full-screen fill executes **before** the `0x072890D8` entry:
a green patch written at entry at `(60,355)` survived a full redraw even
though the sidebar background is painted at some earlier point. If the fill
had run after the patch, the patch would be gone.

【代码推导】A pre-blend at the `0x072895F8` hook is therefore *after* the
background fill and *before* the foreground glyphs. It will not be erased by
the opaque page fill; it will be overdrawn by glyph/text strokes, and it will
replace the already-composed menu panels/sidebar/header (because the blend is
a full-screen CPU write). That is a coverage/ordering problem, not a
"wholesale overwrite by DMP" problem.

【推测】This is the most likely reason the Phase 6 pre-composite branch was
disabled: it made the menu panels disappear or look wrong, not because the DMP
erased the wallpaper. A future pre-composite attempt should blend *after* the
background fill but before the foreground (or use a mask), and must account
for the panels already present.

### 4.2 What this says about post-`vgFinish`

The RET patches were written after `orig()` returned and before the Luminol
`vgFinish()` call (the official caller does not necessarily call `vgFinish`
at this point); they survived and were visible. The WAIT patches were
written after the DMP drain/present; they also survived and were visible. The
FB selected by `surf+0x0E` was the same FB that matched the screen.

【实测】The module's post-`vgFinish` blend (below) also produced visible pixels,
confirming the write path end-to-end.

---

## 5. Luminol module forced-flag run (secondary)

Purpose: check the actual product hook (`feat_menu_bg.c`) against the same FB
selection, without spending time in the Control Center UI. The wallpaper
buffer `0x8F400000` was filled with a constant red word via GDB, and the
module BSS flags were forced after load. QEMU has no D-cache model, so the
GDB fill is immediately visible to the guest; on real hardware the same fill
would need cache maintenance.

Flags forced:

- `g_bg_ready = 1` (`0x0637D938`)
- `g_bg_enabled = 1`, `g_bg_suspended = 0` (`0x0637D958`)
- `g_bg_opacity_idx = 2` (35 %), `g_bg_mode = 0` (`0x0637D950`)
- `g_settle_until` remained `0`; `g_timer_freq = 0x03B9ACA0`.

The BSS addresses above are from the current
`output/luminol/mod_luminol_menu.elf`; re-resolve them with
`arm-none-eabi-nm -n` after any rebuild (the project rule is no hardcoded
module symbols).

**This is not a replacement for the Phase 5 lifecycle test**; it bypasses the
Control Center enable/disable and settle logic. It is useful only for FB
ownership.

Telemetry after the menu opened 【实测】:

| Counter | Before `down` | After one `down` |
|---|---:|---:|
| `g_swap_calls` | 6 | 7 |
| `g_swap_idx` | 1 | 0 |
| `g_swap_fb` | `0x0DD0A800` (B) | `0x0DA0A800` (A) |
| `g_swap_blend_ok` | 1 | 1 |
| `g_swap_blend_no` | 6 | 7 |
| `g_swap_page74/7c` | `0xFF010101` | not re-read |
| `g_swap_ap1/ap2` (A samples) | `0x5A0000FF` (red 90,0,0) | not re-read |
| `g_swap_bp1/bp2` (B samples) | `0x010101FF` (black menu) | not re-read |
| `g_swap_blue` (last strict check) | 0 | not re-read |

Screendump/FB comparison 【实测】 (pre-`down` checkpoint; the screen was not
re-dumped after the final `down`):

- At that checkpoint the screen matched FB **B** (black official menu, yellow
  bar), `surf+0x0E = 1`.
- FB **A** held the red-tinted frame (`(60,355)=(90,0,0)`,
  `(480,300)=(220,220,220)`), i.e. the one successful blend landed on A.
- FB **B** (the displayed menu) was unblended. `g_swap_blend_ok` stayed 1
  while `g_swap_blend_no` incremented 6→7 on the next page compositor call.
  So at the moment the menu became visible, the wallpaper was in the **other**
  buffer, not in the displayed one.

Interpretation:

- 【实测】The hook's FB selection (`idx`/`fb`) matches the official-path
  observation: `idx=1 → B`, `idx=0 → A`.
- 【实测】The one successful blend was visible (red tint), so the
  post-`vgFinish` write path works.
- 【实测】The blend path rejected menu frames: `g_swap_blend_no` grew 6→7 on
  the next page compositor call while `g_swap_blend_ok` stayed 1; the
  displayed FB B was unblended and `g_swap_blue` was 0 at the last check.
- 【推测】The rejection was the strict content predicate, not the FB
  selection: `g_swap_idx`/`g_swap_fb` pointed at the correct buffer pair
  (`1→B`, `0→A`).
- 【推测】The strict predicate is self-defeating on a persistent FB: once a
  buffer is blended, its dark-background samples are no longer dark, so a
  later check on the same buffer fails unless the compositor repaints that
  area. The forced run also bypassed the normal settle/suspend lifecycle, so
  the live-view red frame is **not** evidence of a production bleed bug; it is
  evidence that the predicate/lifecycle, not the FB write, is the fragile
  part.

A proper Phase 5 lifecycle run with `g_swap_ap*/bp*` telemetry is the next
step if this becomes a product issue.

---

## 6. Exact GDB scripts

### 6.1 Compositor/field logger

`/tmp/exp02/bp.gdb` (cleaned; run after QMP `stop`, with a top-level
`continue`):

```gdb
set pagination off
set confirm off
set architecture arm
target remote 127.0.0.1:12402
python
import gdb, struct, time
LOG = open('/tmp/exp02/hits.log', 'a', buffering=1)
T0 = time.time()

def rd(a, n): return gdb.selected_inferior().read_memory(a, n).tobytes()
def u16(a): return struct.unpack('<H', rd(a, 2))[0]
def u32(a): return struct.unpack('<I', rd(a, 4))[0]
def reg(n): return int(gdb.parse_and_eval('$' + n)) & 0xffffffff

FB_A = 0x8DA0A800
FB_B = 0x8DD0A800
PTS = [(60,355),(820,24),(650,520),(480,300),(220,60),(100,600)]

def samples(fb):
    return [u32(fb + (y*1024 + x)*4) for (x,y) in PTS]

def page_info(page):
    surf = u32(page + 0x2C)
    return (surf, u16(page + 0x28), u32(page + 0x74), u32(page + 0x7C),
            u16(surf + 0x0C), u16(surf + 0x0E),
            u32(surf + 0x10), u32(surf + 0x14), u32(surf + 0x04))

class Hit(gdb.Breakpoint):
    def __init__(self, addr, name):
        super().__init__('*0x%08x' % addr, internal=False)
        self.name = name
        self.silent = True
    def stop(self):
        try:
            r0 = reg('r0'); lr = reg('lr'); pc = reg('pc')
            pi = page_info(r0)
            LOG.write("t=%.3f %s pc=%08x lr=%08x r0=%08x surf=%08x p28=%04x "
                      "p74=%08x p7c=%08x s0c=%04x s0e=%04x s10=%08x s14=%08x s04=%08x "
                      "A=%s B=%s\n" % (
                      time.time()-T0, self.name, pc, lr, r0, pi[0], pi[1], pi[2], pi[3],
                      pi[4], pi[5], pi[6], pi[7], pi[8],
                      ','.join('%08x'%v for v in samples(FB_A)),
                      ','.join('%08x'%v for v in samples(FB_B))))
        except Exception as e:
            LOG.write("ERR %s %s\n" % (self.name, e))
        return False

Hit(0x072890D8, 'COMP')
Hit(0x072895F8, 'CALL_A')
Hit(0x0728962E, 'CALL_B')
Hit(0x065D92CA, 'VGFIN')
Hit(0x06508346, 'WAIT9')
end
continue
quit
```

### 6.2 Marker script (PRE / RET / WAIT)

`/tmp/exp02/marker3.gdb` (menu-only; `p74/p7c` gate):

```gdb
set pagination off
set confirm off
set architecture arm
target remote 127.0.0.1:12402
python
import gdb, struct, time
LOG = open('/tmp/exp02/markers3.log', 'a', buffering=1)
LAST_MENU = [False]
def wr(a, d): gdb.selected_inferior().write_memory(a, d)
def u16(a): return struct.unpack('<H', gdb.selected_inferior().read_memory(a,2).tobytes())[0]
def u32(a): return struct.unpack('<I', gdb.selected_inferior().read_memory(a,4).tobytes())[0]
def reg(n): return int(gdb.parse_and_eval('$'+n)) & 0xffffffff
FB_A, FB_B, SURF = 0x8DA0A800, 0x8DD0A800, 0x0B352D38

def mark(fb, x, y, color, w=6, h=6):
    row = struct.pack('<I', color) * w
    for yy in range(y, y+h):
        wr(fb + (yy*1024 + x)*4, row)

class Comp(gdb.Breakpoint):
    def __init__(self): super().__init__('*0x072890D8', internal=False); self.silent=True
    def stop(self):
        page = reg('r0')
        LAST_MENU[0] = (u32(page+0x74) == 0xFF010101 or u32(page+0x7C) == 0xFF010101)
        if LAST_MENU[0]:
            idx = u16(SURF+0x0E); tgt = FB_B if idx else FB_A
            for (x,y,c) in [(60,355,0x00FF00FF),(300,450,0xFFFF00FF),
                            (820,24,0x00FFFFFF),(300,600,0xFF00FFFF)]:
                mark(tgt,x,y,c)
            LOG.write("PRE idx=%d tgt=%08x\n" % (idx,tgt))
        return False

class Ret(gdb.Breakpoint):
    def __init__(self): super().__init__('*0x072895FC', internal=False); self.silent=True
    def stop(self):
        if LAST_MENU[0]:
            idx = u16(SURF+0x0E); tgt = FB_B if idx else FB_A
            mark(tgt,60,500,0x0000FFFF); mark(tgt,300,620,0xFFFFFFFF)
            LOG.write("RET idx=%d tgt=%08x\n" % (idx,tgt))
        return False

class Wait(gdb.Breakpoint):
    def __init__(self): super().__init__('*0x06508346', internal=False); self.silent=True
    def stop(self):
        if LAST_MENU[0]:
            idx = u16(SURF+0x0E); tgt = FB_B if idx else FB_A
            mark(tgt,500,300,0xFF8000FF); mark(tgt,600,300,0xFF00FFFF)
            LOG.write("WAIT idx=%d tgt=%08x\n" % (idx,tgt))
        return False

Comp(); Ret(); Wait()
end
continue
quit
```

### 6.3 FB dump and comparison

```python
# QMP
{"execute":"pmemsave","arguments":{"val":0x8DA0A800,"size":3145728,"filename":"/tmp/exp02/fbA.bin"}}
{"execute":"pmemsave","arguments":{"val":0x8DD0A800,"size":3145728,"filename":"/tmp/exp02/fbB.bin"}}
{"execute":"screendump","arguments":{"filename":"/tmp/exp02/menu.ppm"}}
```

```python
# Compare 960x640 screen with FB A/B; stride 1024, word = (R<<24)|(G<<16)|(B<<8)|A
import struct
from PIL import Image
im = Image.open('/tmp/exp02/menu.ppm').convert('RGB')
W = 1024
def px(buf, x, y):
    w = struct.unpack_from('<I', buf, (y*W + x)*4)[0]
    return ((w >> 24) & 255, (w >> 16) & 255, (w >> 8) & 255)
for name, path in (('A','fbA.bin'), ('B','fbB.bin')):
    buf = open(path,'rb').read()
    same = tot = 0
    for y in range(0,640,13):
        for x in range(0,960,13):
            tot += 1
            same += px(buf,x,y) == im.getpixel((x,y))
    print(name, same, '/', tot)
```

`hit.log` excerpt from the successful run (one line per compositor hit):

```
t=3.457 CALL_A pc=072895f8 lr=066c2553 r0=0b352de8 surf=0b352d38 p28=0000 p74=ff010101 p7c=ff010101 s0c=1000 s0e=0001 s10=0dd0a800 s14=0da0a800 ...
t=5.126 CALL_A ... s0e=0000 ...
t=8.643 CALL_A ... s0e=0001 ...
```

`0x0728962E` (`CALL_B`) never appeared in the menu path.

---

## 7. Implications for a reliable wallpaper hook

1. **Select the FB at the hook entry, not from a guessed front/back flag.**
   Read `surf+0x0E` at the start of the page-composite hook. `0 → A`
   (`0x0DA0A800`), `1 → B` (`0x0DD0A800`). The value at `0x072890D8` entry
   predicted the changed/displayed buffer in 3/3 hits. Do not use
   `surf+0x10/+0x14` as front/back; they are fixed B/A pointers.

2. **Blend after `orig()` + `vgFinish()`, into that FB.** The background fill
   is already done; the foreground text is done; the FB is the one that will
   be presented. This is the current product order and it is the right order
   for a masked overlay. Do not write after `eglSwapBuffers` or to an unknown
   buffer.

3. **Handle flips, not just pixel changes.** The UI flips between two cached
   page buffers. Steps 2/4 in the hit table had zero pixel change but did
   flip the screen. A hook that only reacts to "the FB content changed" will
   miss those flips; hook the compositor call (or the present wrapper), not a
   content diff.

4. **Do not use a predicate that the blend itself invalidates.** The strict
   menu predicate samples dark background pixels. After a blend, those
   pixels are no longer dark; if the compositor does not repaint that area on
   the next flip, the predicate fails and the next frame is left unblended.
   This is visible in the forced-flag run: `g_swap_blend_ok=1` vs
   `g_swap_blend_no=6/7`, and the displayed menu buffer stayed unblended
   while the other buffer held the tint (caveat: that run bypassed the normal
   Control Center enable/settle lifecycle, so treat it as a mechanism probe,
   not a product verdict). Latch the page decision per
   flip/page object, or evaluate the page marker (`page+0x74/0x7C ==
   0xFF010101`) rather than the blended pixels.

5. **Process both A and B before they become front.** A one-shot blend into
   A is not enough; the next flip can expose an unblended B. Either blend on
   every compositor call for the selected buffer, or maintain a per-buffer
   "already blended for this page generation" flag and blend when the buffer
   is composed, not when it is scanned.

6. **Pre-composite is viable only if you want wallpaper over the panels.**
   The DMP background fill is before the `0x072895F8` hook; a pre-blend there
   is not erased by it, but it replaces the already-composed menu panels and
   is overdrawn on glyph strokes. If the design wants the photo *behind* the
   panels, the hook must move between the background fill
   (`0x0728A3AC`) and the foreground (`0x072890D8`), or the blend must be
   masked to the background regions.

7. **Cache maintenance is still a real-HW concern.** QEMU has no D-cache
   model; this experiment cannot validate `DCCMVAC`/`DSB` or the uncached
   alias. The product code already uses a data-only clean + `dsb sy`; keep
   that for real hardware. 【推测/待验证】

8. **Do not hardcode the heap objects.** `page=0x0B352DE8` and
   `surf=0x0B352D38` were stable in QEMU, but they are heap allocations. Use
   the `page` argument and `[page+0x2C]`; the hook ABI already provides them.

---

## 8. Remaining unknowns

1. **Why the strict predicate rejected menu frames** in the forced-flag run
   (`g_swap_blend_ok=1`, `g_swap_blend_no=6/7`, `g_swap_blue=0` at the last
   check), leaving the displayed buffer unblended. Is it the
   self-invalidating dark samples, the header/sidebar sample coordinates, or
   the forced setup bypassing the settle lifecycle? Need a proper Phase 5 run
   with `g_swap_ap*/bp*` and `g_swap_blue` logged per call.
2. **Does `vgFinish()` wait for the DMP render IRQ or only the command
   queue?** 【代码推导】says it is a synchronous submit/wait wrapper
   (`0x065D92CA → 0x06505AAE → 0x0650592E`), but we did not observe the wait
   flag directly.
3. **Full pixel coverage map of `0x072890D8` vs `0x0728A3AC`.** We probed four
   regions; glyph strokes are repainted by the foreground, but the exact
   boundary between background and foreground layers is not mapped.
4. **When is `0x0728962E` used?** It was never hit in the official menu path.
   It is conditional on `(r5 >> 8) & 0xFF == 1`; likely a different page or
   layer. A wallpaper hook installed at both sites must not double-blend.
5. **Real-hardware cache/DMP ownership.** QEMU has no D-cache or DDR
   contention model; the RET/WAIT marker visibility is a QEMU result. Real
   hardware needs the same test with cache-clean and a scope/screendump.
6. **The exact DMP job-to-FB mapping for the `irq surf` fill.** QEMU's model
   shows the fill ranges and colors, but the hardware's fill/rotation
   registers were not traced at the register level in this experiment.

No hypothesis was rejected twice; the main experiment succeeded. The only
blocker was the QEMU ~100 s media timeout on long official-path runs,
worked around by keeping runs <60 s or by loading the module's QEMU guard.

---

## 9. Artifacts (summarized, not raw logs)

All under `/tmp/exp02/` unless noted:

- `flash_full.bin` — private copy, SHA-256 unchanged before/after.
- `qemu_run1.err`, `qemu_run3.err`, `qemu_run4.err`, `qemu_run5.err`,
  `qemu_run6.err` — DMP/key traces.
- `hits.log` — official-path compositor hits (3 entries).
- `markers3.log` — PRE/RET/WAIT marker hits (5 menu redraws, idx 0/1
  alternating).
- `r1_03_before.*`, `r1_04_step{0..4}_*` — official-path FB A/B and
  screenshots.
- `r5_menu*.ppm` — marker screenshots; the menu frames show all probe colors
  (the live-view frames in the same sequence do not).
- `r6_wall*.ppm`, `r6_wall*_A.bin`, `r6_wall*_B.bin` — module forced-flag
  FB/screen state (A red-tinted, B black menu).
- `bp.gdb`, `marker.gdb`, `marker2.gdb`, `marker3.gdb`, `run1.py`,
  `run3.py`, `run4.py`, `run5.py`, `run6.py` — scripts used.

Repository status: no product source, `official_firmware/`, `output/decrypted/`,
`qemu/pvc03v.c`, or Phase 5/6 code was modified. No commit or push was made.

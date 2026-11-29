/* ui_gfx.h — Shared DMP 960x640 graphics, official FDL vector font, input & VFS helpers. */
#ifndef LUMINOL_UI_GFX_H
#define LUMINOL_UI_GFX_H

#include <stdint.h>
#include "luminol_api.h"

/* Verified official firmware addresses (V2.90 prog == ram) */
#define FN_EEP_OW_COMMIT_SAVE   0x068324CBu /* DO NOT CALL from UI: writes 640 KiB incl. lens_hist @ 0x06360000 */
#define FN_RAM_TO_FLASH         0x06809785u /* Thumb: int(const void *src_ram, uint32_t dst_ap, uint32_t len) */
#define EEP_MUTEX_PTR_VA        0x06F492E0u /* *(uint32_t*) = official eep mutex handle (1..0x7FFE) */
#define FN_EEP_MUTEX_LOCK       0x066C23ADu /* Thumb: int(uint32_t mtx) -- WRAPS wait=0xFFFFFFFF (blocks forever!) */
#define FN_TX_MUTEX_GET         0x0677BAE3u /* Thumb: int(mtx, ticks); ticks=0 -> TX_NO_WAIT, returns 0xFFFFFFE1 if taken */
#define TX_NO_WAIT              0u
#define TX_MUTEX_TAKEN          0xFFFFFFE1u /* -31 */
#define FN_EEP_MUTEX_UNLOCK     0x066C2559u /* Thumb: int(uint32_t mtx) */
#define FN_SLEEP_MS             0x066C23E9u /* Thumb: RTOS task sleep (ticks, ~10ms/tick) */
#define FN_UI_REPAINT           0x0683291Du /* Thumb: trigger official DMP UI redraw */
#define FN_SOUND_PLAY_WRAP      0x0647994Du /* Thumb: sound_play(id, arg) */
#define FN_DCACHE_CLEAN         0x0640FF3Du /* Thumb: official 64B DCCMVAC + DMB */
#define FN_SD_MKDIR             0x065C6CFDu /* Thumb: int(const char *path), prog==ram verified */

/* Verified official OpenVG 1.1 & FDL vector font APIs (program + postboot1 V2.90) */
#define FN_EGL_GET_CURR         0x065DAAB5u
#define FN_VG_FINISH            0x065D92CBu
#define FN_VG_LOAD_IDENTITY     0x065D92F3u
#define FN_VG_LOAD_MATRIX       0x065D9307u
#define FN_VG_GET_MATRIX        0x065D931Fu
#define FN_VG_TRANSLATE         0x065D934Fu
#define FN_VG_SCALE             0x065D936Bu
#define FN_VG_SETI              0x065D93D7u
#define FN_VG_GETI              0x065D9451u
#define FN_TEXT_CREATE_PATH     0x072A09B7u
#define FN_TEXT_RELEASE_PATH    0x072A09BFu
#define FN_TEXT_DRAW_PATH       0x072A09F1u

#define VG_MATRIX_MODE          0x1100u
#define VG_BLEND_MODE           0x1101u
#define VG_FILL_RULE            0x1104u
#define VG_RENDERING_QUALITY    0x1112u
#define VG_SCISSORING           0x1131u
#define VG_MATRIX_PATH_USER     0x1400u

#define FDL_CTX_PTR_VA          0x0B14BF4Cu

/* Active DMP SMAPH-H double color buffers (uncached alias, 1024x768, top-down 960x640) */
#define DMP_FB0_BASE            0x8DA0A800u
#define DMP_FB1_BASE            0x8DD0A800u
#define DMP_FB_W                1024u
#define DMP_FB_H                768u
#define LCD_W                   960u
#define LCD_H                   640u

/* Sound table @ 0x06E35100: 28 entries x 32 bytes (8 x uint32_t) */
#define SOUND_TABLE_VA          0x06E35100u
#define SOUND_SLOT_COUNT        28u

typedef struct {
    uint32_t id;        /* +0x00: slot index 0..27 */
    uint32_t addr;      /* +0x04: primary PCM virt addr (bit31=0) */
    uint32_t addr2;     /* +0x08: secondary PCM virt addr */
    uint32_t pad0;      /* +0x0C */
    uint32_t pad1;      /* +0x10 */
    uint32_t size;      /* +0x14: PCM length in BYTES (samples * 2) */
    uint32_t cfg_ptr;   /* +0x18: firmware config ptr */
    uint32_t flags;     /* +0x1C: usually 1 */
} s5_sound_entry_t;

_Static_assert(sizeof(s5_sound_entry_t) == 32u, "s5_sound_entry_t must be 32 bytes");

/* Unified 8 MiB scratch RAM map (shared across SFX, Menu Wallpaper, Memory Diagnostics) */
#define SCRATCH_PHYS_START      0x8F000000u
#define SCRATCH_PHYS_END        0x8F800000u
#define SCRATCH_BLOCK_SIZE      1024u
#define SCRATCH_TOTAL_BLOCKS    ((SCRATCH_PHYS_END - SCRATCH_PHYS_START) / SCRATCH_BLOCK_SIZE)

/* Luminol hard-reserved regions inside 0x8F000000..0x8F800000 */
#define LMN_STACK_PHYS_START    0x8F1F0000u
#define LMN_STACK_PHYS_END      0x8F200000u
#define LMN_DIAG_PHYS_START     0x8F300000u
#define LMN_DIAG_PHYS_END       0x8F301000u
#define LMN_BG_PHYS_START       0x8F400000u /* 960*640*4 = 2,457,600 B (2,400 KiB), rounded to 2,432 KiB */
#define LMN_BG_PHYS_END         0x8F660000u

/* Fixed scratch reservation registry. WIN1 VA 0x0Fxxxxxx aliases PA 0x8Fxxxxxx
 * (it is NOT separate RAM), so every fixed buffer in the 8 MiB audio pool MUST
 * be registered here. The SFX allocator and Memory Diagnostics both consult it. */
typedef struct {
    uint32_t start;  /* physical start, inclusive */
    uint32_t end;    /* physical end, exclusive */
} lmn_region_t;

const lmn_region_t *lmn_regions(uint32_t *count);
int lmn_region_overlaps(uint32_t phys_start, uint32_t phys_end);

/* Color helpers (0xRRGGBBAA) */
#define S5_RGBA(r, g, b, a) \
    (((uint32_t)(r) << 24) | ((uint32_t)(g) << 16) | ((uint32_t)(b) << 8) | (uint32_t)(a))
#define S5_RGB(r, g, b)         S5_RGBA((r), (g), (b), 0xFFu)

/* Fixed Luminol Cyan Design Palette */
#define COL_ACCENT              S5_RGB(0x38, 0xBD, 0xF8)
#define COL_BG                  S5_RGB(0x0F, 0x17, 0x2A)
#define COL_SIDEBAR             S5_RGB(0x14, 0x1E, 0x30)
#define COL_PANEL               S5_RGB(0x1E, 0x29, 0x3B)
#define COL_ROW_SEL             S5_RGB(0x28, 0x37, 0x4F)
#define COL_BORDER              S5_RGB(0x33, 0x41, 0x55)
#define COL_TXT_HI              S5_RGB(0xF8, 0xFA, 0xFC)
#define COL_TXT_DIM             S5_RGB(0x94, 0xA3, 0xB8)
#define COL_GREEN               S5_RGB(0x10, 0xB9, 0x81)
#define COL_AMBER               S5_RGB(0xF5, 0x9E, 0x0B)
#define COL_RED                 S5_RGB(0xEF, 0x44, 0x44)
#define COL_SLATE               S5_RGB(0x47, 0x55, 0x69)

/* Key bitmask for menu polling */
#define BTN_UP                  (1u << 0)
#define BTN_DOWN                (1u << 1)
#define BTN_LEFT                (1u << 2)
#define BTN_RIGHT               (1u << 3)
#define BTN_SET                 (1u << 4)
#define BTN_BACK                (1u << 5)

typedef struct {
    uint32_t active;
    uint32_t saved_mm;
    uint32_t saved_sciss;
    uint32_t saved_blend;
    uint32_t saved_fill;
    uint32_t saved_qual;
    float    saved_mat[9];
} ui_fdl_frame_t;

/* Memory & string utilities */
void     mem_copy(void *dst, const void *src, uint32_t n);
void     mem_zero(void *dst, uint32_t n);
void     u32_to_dec(uint32_t v, char *buf);
void     u32_to_hex8(uint32_t v, char *buf);
char    *str_append(char *dst, char *end, const char *s);
char    *str_append_u32(char *dst, char *end, uint32_t v);
char    *str_append_hex8(char *dst, char *end, uint32_t v);
uint32_t i32_to_f32_bits(int32_t v);

/* Graphics & FDL text rendering */
void ui_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgba);
void ui_draw_border(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgba);
void ui_copy_fb(uint32_t dst_base, uint32_t src_base);
/* Incremental redraw support (menu perf): rects are in screen pixels. */
typedef struct { uint16_t x, y, w, h; } ui_rect_t;
void ui_wait_gpu(void);   /* wait for any pending official DMP draw before CPU fills */
void ui_copy_rect(uint32_t dst_base, uint32_t src_base, const ui_rect_t *r);
int  ui_last_drawn_fb(void); /* FB the GPU text pass landed in last full sync: 0/1, -1 unknown */
void ui_fdl_end_sync_rects(const ui_fdl_frame_t *st, const ui_rect_t *rects, uint32_t n);
int  ui_fdl_begin(ui_fdl_frame_t *st);
void ui_fdl_text(int32_t x, int32_t screen_y, uint8_t size_px, uint32_t rgba, const char *utf8);
void ui_fdl_end_sync(const ui_fdl_frame_t *st, uint32_t header_bg_rgba);
void ui_draw_chrome(const char *title, const char *subtitle, const char *footer_msg);

/* Hardware input & RTOS sleep */
void     ui_sleep_ticks(uint32_t ticks);
uint32_t ui_now32(void);
uint32_t ui_timer_freq(void);
int      ui_power_switch_is_off(void);
uint32_t ui_poll_buttons(void);
void     ui_wait_release(uint32_t mask);

/* Official VFS helpers: "<drive>:\<rel_path>" with automatic a:\ <-> b:\ fallback.
 * ui_sd_open() maps mode==0 -> disp=2 (OPEN_EXISTING) and mode!=0 -> disp=1 (CREATE_ALWAYS). */
int ui_sd_open(const luminol_ctx_t *ctx, s5_file_t *f, const char *rel_path, int mode);
int ui_sd_mkdir(const luminol_ctx_t *ctx, const char *rel_dir);

#endif /* LUMINOL_UI_GFX_H */

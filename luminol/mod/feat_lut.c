/* feat_lut.c — Phase 6: Real-Time 3D LUT JPEG Direct Output + On-Camera .CUBE/.VLT Loader.
 *
 * Reference: playground/Lumix_Tool/{payloads/lut/cdu_lut_fast.c, cdu_lut_lossless.c,
 * app/python/s5focus.py, app/src/tools/lut/vltConverter.mjs}.
 *
 * Zero-Collision Luminol Architecture (V2.90 MC801):
 *   - Hook code lives inside LUMINOL.BIN at 0x06374000+ (never touches 0x06370000 ctx!).
 *   - 0x068243C0 (CDU JPEG start: stmdb sp!, {r4-r9, lr}) patched with a single 4-byte
 *     Thumb-2 B.W (~4.7 MiB < 16 MiB) into feat_lut_trampoline() via ctx->patch_u16().
 *   - 0x066AE770 (Playback double-LUT fix: beq.n 13d0 -> b.n 13e0) patched via ctx->patch_u16().
 *   - Baked 9x9x33 YUV LUT (10,692 B) / 9^3 RGB LUT (2,916 B) lives in WIN0 L1-cached .bss
 *     (never collides with NAND Resource L=4 @ 0x06371000..0x06372xxx!).
 *   - Runtime telemetry lives in .bss and mirrors to 0x8F300100 (never overwrites
 *     luminol_diag_t @ 0x8F300000 or QEMU staging @ 0x8F300080!).
 *   - On-camera .CUBE/.VLT parser + built-in presets (CINEWARM, BW_HC) write strictly
 *     2,920 bytes (+0x000..+0xB67) into Set1..Set4 (0x062B6C00..0x062B9B67), strictly
 *     preserving every +0xBFE eep_ow sector sentinel (0x717F/0x76FC/0x484F/0xD184).
 */
#include <stddef.h>
#include "feat_lut.h"
#include "ui_gfx.h"

/* Verified MC801 V2.90 firmware addresses & stock instruction anchors */
#define LUT_HOOK_VA             0x068243C0u /* stmdb sp!, {r4-r9, lr} = 2de9 f043 */
#define LUT_HOOK_NEXT_VA        0x068243C4u /* mov r4, r0; ldr r0, [r0, #0] = 0446 0068 */
#define LUT_HOOK_ORIG_H0        0xE92Du
#define LUT_HOOK_ORIG_H1        0x43F0u
#define LUT_HOOK_NEXT_H0        0x4604u
#define LUT_HOOK_NEXT_H1        0x6800u

#define LUT_PLAY_PREV_VA        0x066AE76Eu /* tst r0, r1 = 0842 */
#define LUT_PLAY_VA             0x066AE770u /* beq.n = 13d0 -> b.n = 13e0 */
#define LUT_PLAY_PREV_ORIG      0x4208u
#define LUT_PLAY_ORIG           0xD013u
#define LUT_PLAY_PATCH          0xE013u

#define LUT_IDX_MAP_VA          0x06E39EB4u /* 1,458 x u16 Panasonic 9^3 octant map */
#define LUT_VA_MON_VA           0x08BDC310u /* 1 = V-Log View Assist (Monitor) ON */
#define LUT_VA_ID_VA            0x08BDC330u /* active LUT slot 0..4 */
#define LUT_SLOTS_PTR_VA        0x08A9D47Cu /* uint32_t[5] -> 0x062B6000 + i*0xC00 */
#define LUT_SLOT_MIN_VA         0x062B6000u
#define LUT_SLOT_MAX_VA         0x062B9C00u
#define LUT_BEEF_MAGIC          0x0001BEEFu
#define LUT_BEEF_BYTES          2920u       /* strictly < 0xBFE eep_ow sentinel! */

/* Uncached telemetry mirror inside Luminol's 4 KiB diag page (above 0x8F300000 & 0x8F300080) */
#define LUT_TELEM_VA            0x8F300100u

/* Optional QEMU-only staging extension at 0x8F300080 (never active on real HW drive 0/1) */
#define QEMU_STAGE_VA           0x8F300080u
#define QEMU_STAGE_MAGIC        0x554D4551u /* "QEMU" */

typedef struct {
    uint32_t magic;
    uint32_t wav_ptr;
    uint32_t wav_len;
    uint32_t img_ptr;
    uint32_t img_len;
    uint32_t lut_ptr;
    uint32_t lut_len;
} qemu_stage_ext_t;

typedef struct {
    uint32_t magic;        /* 0x4C55543B (Fast) or 0x4C55543A (Lossless) */
    uint32_t hook_calls;   /* total CDU entries seen */
    uint32_t last_thumb_y; /* thumbnail dedup addr */
    uint32_t baked_count;  /* total frames baked */
    uint32_t last_w;
    uint32_t last_h;
    uint32_t last_y_addr;
    uint32_t last_va_id;
    uint32_t last_lut_ptr;
    uint32_t last_dly_rc;
    uint32_t last_is_bw;
    uint32_t last_lr;
} lut_telem_t;

typedef int32_t (*dly_tsk_fn)(uint32_t ticks);

/* Panasonic 8-subtable byte offsets inside 2,920-byte 0x0001BEEF blob */
static const uint16_t k_beef_sub_off[8] = {
    0x004u, 0x1F8u, 0x388u, 0x518u, 0x658u, 0x7E8u, 0x928u, 0xA68u
};

static const char *const k_slot_labels[5] = {
    "Vlog_709", "SET1", "SET2", "SET3", "SET4"
};

/* Runtime hook control & L1-cached baked LUT work buffer (WIN0 .bss, zero stack pressure!) */
static volatile uint8_t  g_lut_enabled;
static volatile uint8_t  g_lut_mode;         /* 0 = Fast 9x9x33, 1 = Lossless 9^3 */
static volatile uint8_t  g_hook_installed;
/* Fixed scratch in WIN1, below the module test staging area at 0x0F100000.
 * Keeping this out of .bss prevents the module's zero-fill from crossing into
 * the firmware's runtime overlay at 0x06380000. */
#define LUT_WORK_PA 0x0F0C0000u
static uint32_t *const   g_lut_work = (uint32_t *)LUT_WORK_PA; /* 9*9*33 = 2673 words (also holds 729 RGB / 256 BW) */
static uint32_t          g_cache_ptr;
static uint32_t          g_cache_hash;
static uint8_t           g_cache_mode;
static uint8_t           g_cache_is_bw;
static uint8_t           g_cache_valid;
static lut_telem_t       g_telem;

/* Lossless boot-time snapshot for Set1..Set4 (only saved on first Luminol write) */
static uint8_t           g_slot_snap_valid[5];
#define LUT_SNAP_PA 0x0F0D0000u
static uint8_t *const    g_slot_snap = (uint8_t *)LUT_SNAP_PA; /* slots 1..4 -> index slot-1 */

/* Streaming line buffer for SD .cube / .vlt parsing (2 KiB is ample: lines are
 * <=128 B). MemDiag's packed block map is stack-local, so no .bss band is
 * shared with it. */
static uint8_t           g_lut_io_buf[2048];

/* ---- ARMv7 DSP saturation & 4x unrolled cache maintenance --------------- */
static inline int32_t usat8(int32_t v)
{
    int32_t res;
    __asm__ ("usat %0, #8, %1" : "=r"(res) : "r"(v));
    return res;
}

static inline int32_t ssat8(int32_t v)
{
    int32_t res;
    __asm__ ("ssat %0, #8, %1" : "=r"(res) : "r"(v));
    return res;
}

static inline int32_t ssat7(int32_t v)
{
    int32_t res;
    __asm__ ("ssat %0, #7, %1" : "=r"(res) : "r"(v));
    return res;
}

static inline void dcimvac_lines(uint32_t addr, uint32_t len)
{
    uint32_t p = addr & ~63u;
    uint32_t end = addr + len;
    while (p + 256u <= end) {
        uint32_t p1 = p + 64u, p2 = p + 128u, p3 = p + 192u;
        __asm__ volatile (
            "mcr p15, 0, %0, c7, c14, 1\n\t"
            "mcr p15, 0, %1, c7, c14, 1\n\t"
            "mcr p15, 0, %2, c7, c14, 1\n\t"
            "mcr p15, 0, %3, c7, c14, 1"
            :: "r"(p), "r"(p1), "r"(p2), "r"(p3) : "memory"
        );
        p += 256u;
    }
    while (p < end) {
        __asm__ volatile ("mcr p15, 0, %0, c7, c14, 1" :: "r"(p) : "memory");
        p += 64u;
    }
}

static inline void dccmvac_lines(uint32_t addr, uint32_t len)
{
    uint32_t p = addr & ~63u;
    uint32_t end = addr + len;
    while (p + 256u <= end) {
        uint32_t p1 = p + 64u, p2 = p + 128u, p3 = p + 192u;
        __asm__ volatile (
            "mcr p15, 0, %0, c7, c10, 1\n\t"
            "mcr p15, 0, %1, c7, c10, 1\n\t"
            "mcr p15, 0, %2, c7, c10, 1\n\t"
            "mcr p15, 0, %3, c7, c10, 1"
            :: "r"(p), "r"(p1), "r"(p2), "r"(p3) : "memory"
        );
        p += 256u;
    }
    while (p < end) {
        __asm__ volatile ("mcr p15, 0, %0, c7, c10, 1" :: "r"(p) : "memory");
        p += 64u;
    }
}

/* ---- Branchless tetrahedral + SWAR 3D LUT interpolation ---------------- */
static inline void lut_tetra9_swar(const uint32_t lut[729], uint32_t r, uint32_t g, uint32_t b,
                                   int32_t *or_out, int32_t *og_out, int32_t *ob_out)
{
    uint32_t ri = r >> 5, rf = r & 31u;
    uint32_t gi = g >> 5, gf = g & 31u;
    uint32_t bi = b >> 5, bf = b & 31u;

    const uint32_t *p = lut + (ri * 9u + gi) * 9u + bi;
    uint32_t a = (rf << 8) | 81u;
    uint32_t x = (gf << 8) | 9u;
    uint32_t c = (bf << 8) | 1u;
    uint32_t t;
    if (a < x) { t = a; a = x; x = t; }
    if (x < c) { t = x; x = c; c = t; }
    if (a < x) { t = a; a = x; x = t; }

    uint32_t smax = a & 0xFFu, smid = x & 0xFFu;
    uint32_t fmax = a >> 8,    fmid = x >> 8, fmin = c >> 8;
    uint32_t w0 = 32u - fmax, w1 = fmax - fmid, w2 = fmid - fmin, w3 = fmin;

    uint32_t p0 = p[0];
    uint32_t p1 = p[smax];
    uint32_t p2 = p[smax + smid];
    uint32_t p3 = p[91];

    uint32_t rb = w0 * (p0 & 0x00FF00FFu) + w1 * (p1 & 0x00FF00FFu)
                + w2 * (p2 & 0x00FF00FFu) + w3 * (p3 & 0x00FF00FFu) + 0x00100010u;
    uint32_t gg = w0 * ((p0 >> 8) & 0xFFu) + w1 * ((p1 >> 8) & 0xFFu)
                + w2 * ((p2 >> 8) & 0xFFu) + w3 * ((p3 >> 8) & 0xFFu) + 16u;

    *or_out = (int32_t)((rb >> 5) & 0xFFu);
    *ob_out = (int32_t)(rb >> 21);
    *og_out = (int32_t)(gg >> 5);
}

static uint32_t hash_beef_blob(uint32_t lut_addr)
{
    const volatile uint32_t *w = (const volatile uint32_t *)(lut_addr | 0x80000000u);
    uint32_t h = 2166136261u;
    for (uint32_t i = 0u; i < LUT_BEEF_BYTES / 4u; i++) {
        h ^= w[i];
        h *= 16777619u;
    }
    return h;
}

/* Unpack 0x0001BEEF hardware LUT -> 729 RGB entries (or 256-entry BW / 2673-entry Direct YUV).
 * Isolated stack frame popped BEFORE pixel loop & uITRON dly_tsk runs! */
__attribute__((noinline))
static uint32_t prepare_lut_tables(uint32_t lut_addr, uint8_t mode, uint32_t work[2673])
{
    const uint8_t *blob = (const uint8_t *)(lut_addr | 0x80000000u);
    const uint16_t *idx_map = (const uint16_t *)LUT_IDX_MAP_VA;
    uint32_t rgb9[729];
    uint32_t is_bw = 1u;

    for (uint32_t g = 0u; g < 9u; g++) {
        for (uint32_t b = 0u; b < 9u; b++) {
            for (uint32_t r = 0u; r < 9u; r++) {
                uint32_t hw_flat = (g * 9u + b) * 9u + r;
                uint32_t tnum = idx_map[hw_flat * 2u + 0u];
                uint32_t idx  = idx_map[hw_flat * 2u + 1u];
                uint32_t off  = (uint32_t)k_beef_sub_off[tnum & 7u] + (idx << 2);
                uint32_t w    = *(const volatile uint32_t *)(blob + off);
                uint32_t g6   = (w >> 12) & 0x3Fu;
                uint32_t b6   = (w >> 6)  & 0x3Fu;
                uint32_t r6   =  w        & 0x3Fu;
                if (r6 != g6 || g6 != b6)
                    is_bw = 0u;
                uint32_t r8   = (r6 << 2) | (r6 >> 4);
                uint32_t g8   = (g6 << 2) | (g6 >> 4);
                uint32_t b8   = (b6 << 2) | (b6 >> 4);
                rgb9[(r * 9u + g) * 9u + b] = r8 | (g8 << 8) | (b8 << 16);
            }
        }
    }

    if (is_bw) {
        uint8_t *ytab = (uint8_t *)work;
        for (uint32_t v = 0u; v < 256u; v++) {
            uint32_t i = v >> 5, f = v & 31u;
            uint32_t i1 = (i < 8u) ? (i + 1u) : 8u;
            uint32_t c0 = rgb9[(i * 9u + i) * 9u + i] & 0xFFu;
            uint32_t c1 = rgb9[(i1 * 9u + i1) * 9u + i1] & 0xFFu;
            ytab[v] = (uint8_t)((c0 * (32u - f) + c1 * f + 16u) >> 5);
        }
        return 1u;
    }

    if (mode != 0u) {
        /* Lossless mode: keep exact 729 RGB table */
        for (uint32_t i = 0u; i < 729u; i++)
            work[i] = rgb9[i];
        return 0u;
    }

    /* Fast mode: pre-bake 9x9x33 Direct YUV->YUV LUT */
    uint32_t idx = 0u;
    for (int32_t cbi = 0; cbi < 9; cbi++) {
        int32_t cb = (cbi << 4) - 64;
        int32_t dB = (454 * cb) >> 8;
        int32_t g_cb = 88 * cb;
        for (int32_t cri = 0; cri < 9; cri++) {
            int32_t cr = (cri << 4) - 64;
            int32_t dR = (359 * cr) >> 8;
            int32_t dG = (g_cb + 183 * cr) >> 8;
            for (int32_t yi = 0; yi < 33; yi++) {
                int32_t y = (yi == 32) ? 255 : (yi << 3);
                int32_t ro, go, bo;
                lut_tetra9_swar(rgb9,
                                (uint32_t)usat8(y + dR),
                                (uint32_t)usat8(y - dG),
                                (uint32_t)usat8(y + dB),
                                &ro, &go, &bo);
                uint32_t ny  = (uint32_t)usat8((77 * ro + 150 * go + 29 * bo + 128) >> 8);
                uint32_t ncb = (uint32_t)(ssat8((-43 * ro - 85 * go + 128 * bo + 128) >> 8) + 128);
                uint32_t ncr = (uint32_t)(ssat8((128 * ro - 107 * go - 21 * bo + 128) >> 8) + 128);
                work[idx++] = ny | (ncb << 8) | (ncr << 16);
            }
        }
    }
    return 0u;
}

/* ---- Three NV16 pixel engines: B&W fast, Fast Direct YUV, Lossless RGB - */
static void apply_lut_nv16_bw(uint32_t y_addr, uint32_t uv_addr,
                              uint32_t w, uint32_t h,
                              uint32_t y_stride, uint32_t uv_stride,
                              const uint8_t ytab[256])
{
    uint8_t *y_base  = (uint8_t *)y_addr;
    uint8_t *uv_base = (uint8_t *)uv_addr;
    uint32_t words = w >> 2;

    for (uint32_t row = 0u; row < h; row++) {
        uint8_t *y_row  = y_base  + row * y_stride;
        uint8_t *uv_row = uv_base + row * uv_stride;
        if ((row & 7u) == 0u) {
            uint32_t strip = (h - row < 8u) ? (h - row) : 8u;
            for (uint32_t s = 0u; s < strip; s++)
                dcimvac_lines((uint32_t)(y_row + s * y_stride), w);
            __asm__ volatile ("dsb sy" ::: "memory");
        }
        uint32_t *yp  = (uint32_t *)y_row;
        uint32_t *uvp = (uint32_t *)uv_row;
        for (uint32_t i = 0u; i < words; i++) {
            uint32_t y4 = yp[i];
            uint32_t ny = (uint32_t)ytab[y4 & 0xFFu]
                        | ((uint32_t)ytab[(y4 >> 8) & 0xFFu] << 8)
                        | ((uint32_t)ytab[(y4 >> 16) & 0xFFu] << 16)
                        | ((uint32_t)ytab[y4 >> 24] << 24);
            yp[i]  = ny;
            uvp[i] = 0u;
        }
        dccmvac_lines((uint32_t)y_row, w);
        dccmvac_lines((uint32_t)uv_row, w);
    }
    __asm__ volatile ("dsb sy" ::: "memory");
}

static inline void sample_yuv_presorted(const uint32_t *uv_ptr, uint32_t y,
                                        uint32_t u0, uint32_t u1,
                                        uint32_t *ny_out, uint32_t *ncb_out, uint32_t *ncr_out)
{
    const uint32_t *p = uv_ptr + (y >> 3);
    uint32_t a = u0, b = u1, c = ((y & 7u) << 11) | 1u;
    uint32_t t;
    if (b < c) { t = b; b = c; c = t; }
    if (a < b) { t = a; a = b; b = t; }

    uint32_t smax = a & 0x3FFu, smid = b & 0x3FFu;
    uint32_t fmax = a >> 10,    fmid = b >> 10, fmin = c >> 10;
    uint32_t w0 = 16u - fmax, w1 = fmax - fmid, w2 = fmid - fmin, w3 = fmin;

    uint32_t p0 = p[0];
    uint32_t p1 = p[smax];
    uint32_t p2 = p[smax + smid];
    uint32_t p3 = p[331];

    uint32_t ycr = w0 * (p0 & 0x00FF00FFu) + w1 * (p1 & 0x00FF00FFu)
                 + w2 * (p2 & 0x00FF00FFu) + w3 * (p3 & 0x00FF00FFu) + 0x00080008u;
    uint32_t cbs = w0 * ((p0 >> 8) & 0xFFu) + w1 * ((p1 >> 8) & 0xFFu)
                 + w2 * ((p2 >> 8) & 0xFFu) + w3 * ((p3 >> 8) & 0xFFu) + 8u;

    *ny_out  = (ycr >> 4) & 0xFFu;
    *ncr_out = (ycr >> 20);
    *ncb_out = (cbs >> 4);
}

static int32_t apply_lut_nv16_fast(uint32_t y_addr, uint32_t uv_addr,
                                   uint32_t w, uint32_t h,
                                   uint32_t y_stride, uint32_t uv_stride,
                                   const uint32_t yuv_lut[2673])
{
    uint8_t *y_base  = (uint8_t *)y_addr;
    uint8_t *uv_base = (uint8_t *)uv_addr;
    uint32_t pairs = w >> 1;
    uint32_t do_yield = (w >= 2400u) ? 1u : 0u;
    dly_tsk_fn dly_tsk = (dly_tsk_fn)FN_SLEEP_MS;
    int32_t last_dly_rc = 0x7FFFu;

    for (uint32_t row = 0u; row < h; row++) {
        uint8_t *y_row  = y_base  + row * y_stride;
        uint8_t *uv_row = uv_base + row * uv_stride;

        if ((row & 7u) == 0u) {
            uint32_t strip = (h - row < 8u) ? (h - row) : 8u;
            for (uint32_t s = 0u; s < strip; s++) {
                dcimvac_lines((uint32_t)(y_row  + s * y_stride), w);
                dcimvac_lines((uint32_t)(uv_row + s * uv_stride), w);
            }
            __asm__ volatile ("dsb sy" ::: "memory");
        }

        uint16_t *yp  = (uint16_t *)y_row;
        uint16_t *uvp = (uint16_t *)uv_row;

        for (uint32_t px = 0u; px < pairs; px++) {
            if ((px & 31u) == 0u) {
                __builtin_prefetch(&yp[px + 64u], 1, 0);
                __builtin_prefetch(&uvp[px + 64u], 1, 0);
            }

            uint32_t y16  = yp[px];
            uint32_t uv16 = uvp[px];

            uint32_t y0 = y16 & 0xFFu;
            uint32_t y1 = y16 >> 8;
            int32_t cb = ssat7((int32_t)(int8_t)(uv16 & 0xFFu));
            int32_t cr = ssat7((int32_t)(int8_t)(uv16 >> 8));

            uint32_t cb_u = (uint32_t)(cb + 64);
            uint32_t cr_u = (uint32_t)(cr + 64);

            const uint32_t *uv_ptr = yuv_lut + ((cb_u >> 4) * 9u + (cr_u >> 4)) * 33u;
            uint32_t u0 = (((cb_u & 15u) << 10) | 297u);
            uint32_t u1 = (((cr_u & 15u) << 10) | 33u);
            if (u0 < u1) { uint32_t t = u0; u0 = u1; u1 = t; }

            uint32_t ny0, ncb0, ncr0;
            sample_yuv_presorted(uv_ptr, y0, u0, u1, &ny0, &ncb0, &ncr0);

            int32_t dy = (int32_t)y1 - (int32_t)y0;
            uint32_t ny1, ncb_u, ncr_u;
            if ((uint32_t)(dy + 3) <= 6u) {
                ny1   = (uint32_t)usat8((int32_t)ny0 + ((dy * 3) >> 1));
                ncb_u = ncb0;
                ncr_u = ncr0;
            } else {
                uint32_t ncb1, ncr1;
                sample_yuv_presorted(uv_ptr, y1, u0, u1, &ny1, &ncb1, &ncr1);
                ncb_u = (ncb0 + ncb1) >> 1;
                ncr_u = (ncr0 + ncr1) >> 1;
            }

            yp[px]  = (uint16_t)(ny0 | (ny1 << 8));
            uvp[px] = (uint16_t)((ncb_u | (ncr_u << 8)) ^ 0x8080u);
        }

        dccmvac_lines((uint32_t)y_row, w);
        dccmvac_lines((uint32_t)uv_row, w);

        if (do_yield && ((row & 63u) == 63u)) {
            __asm__ volatile ("dsb sy" ::: "memory");
            last_dly_rc = dly_tsk(4u);
        }
    }
    __asm__ volatile ("dsb sy" ::: "memory");
    return last_dly_rc;
}

static int32_t apply_lut_nv16_lossless(uint32_t y_addr, uint32_t uv_addr,
                                       uint32_t w, uint32_t h,
                                       uint32_t y_stride, uint32_t uv_stride,
                                       const uint32_t lut[729])
{
    uint8_t *y_base  = (uint8_t *)y_addr;
    uint8_t *uv_base = (uint8_t *)uv_addr;
    uint32_t pairs = w >> 1;
    uint32_t do_yield = (w >= 1200u) ? 1u : 0u;
    dly_tsk_fn dly_tsk = (dly_tsk_fn)FN_SLEEP_MS;
    int32_t last_dly_rc = 0x7FFFu;

    for (uint32_t row = 0u; row < h; row++) {
        uint8_t *y_row  = y_base  + row * y_stride;
        uint8_t *uv_row = uv_base + row * uv_stride;

        if ((row & 7u) == 0u) {
            uint32_t strip = (h - row < 8u) ? (h - row) : 8u;
            for (uint32_t s = 0u; s < strip; s++) {
                dcimvac_lines((uint32_t)(y_row  + s * y_stride), w);
                dcimvac_lines((uint32_t)(uv_row + s * uv_stride), w);
            }
            __asm__ volatile ("dsb sy" ::: "memory");
        }

        uint16_t *yp  = (uint16_t *)y_row;
        uint16_t *uvp = (uint16_t *)uv_row;

        for (uint32_t px = 0u; px < pairs; px++) {
            if ((px & 31u) == 0u) {
                __builtin_prefetch(&yp[px + 64u], 1, 0);
                __builtin_prefetch(&uvp[px + 64u], 1, 0);
            }

            uint32_t y16  = yp[px];
            uint32_t uv16 = uvp[px];

            int32_t y0 = (int32_t)(y16 & 0xFFu);
            int32_t y1 = (int32_t)(y16 >> 8);
            int32_t cb = (int32_t)(int8_t)(uv16 & 0xFFu);
            int32_t cr = (int32_t)(int8_t)(uv16 >> 8);

            int32_t dR = (359 * cr) >> 8;
            int32_t dG = (88 * cb + 183 * cr) >> 8;
            int32_t dB = (454 * cb) >> 8;

            int32_t or0, og0, ob0;
            lut_tetra9_swar(lut,
                            (uint32_t)usat8(y0 + dR),
                            (uint32_t)usat8(y0 - dG),
                            (uint32_t)usat8(y0 + dB),
                            &or0, &og0, &ob0);

            int32_t ny0 = usat8((77 * or0 + 150 * og0 + 29 * ob0 + 128) >> 8);
            int32_t ny1, ar, ag, ab;

            if (y1 == y0) {
                ny1 = ny0;
                ar = or0; ag = og0; ab = ob0;
            } else {
                int32_t or1, og1, ob1;
                lut_tetra9_swar(lut,
                                (uint32_t)usat8(y1 + dR),
                                (uint32_t)usat8(y1 - dG),
                                (uint32_t)usat8(y1 + dB),
                                &or1, &og1, &ob1);
                ny1 = usat8((77 * or1 + 150 * og1 + 29 * ob1 + 128) >> 8);
                ar = (or0 + or1) >> 1;
                ag = (og0 + og1) >> 1;
                ab = (ob0 + ob1) >> 1;
            }

            int32_t ncb = ssat8((-43 * ar - 85 * ag + 128 * ab + 128) >> 8);
            int32_t ncr = ssat8((128 * ar - 107 * ag - 21 * ab + 128) >> 8);

            yp[px]  = (uint16_t)((uint32_t)ny0 | ((uint32_t)ny1 << 8));
            uvp[px] = (uint16_t)(((uint32_t)(uint8_t)(int8_t)ncb) | (((uint32_t)(uint8_t)(int8_t)ncr) << 8));
        }

        dccmvac_lines((uint32_t)y_row, w);
        dccmvac_lines((uint32_t)uv_row, w);

        if (do_yield && ((row & 31u) == 31u)) {
            __asm__ volatile ("dsb sy" ::: "memory");
            last_dly_rc = dly_tsk(4u);
        }
    }
    __asm__ volatile ("dsb sy" ::: "memory");
    return last_dly_rc;
}

/* ---- CDU JPEG Encoder Hook + Naked Trampoline -------------------------- */
__attribute__((used))
void feat_lut_cdu_hook(uint32_t *p, uint32_t caller_lr)
{
    g_telem.magic = (g_lut_mode == 0u) ? 0x4C55543Bu : 0x4C55543Au;
    g_telem.hook_calls++;
    g_telem.last_lr = caller_lr;

    if (!g_lut_enabled || !p)
        goto mirror_out;

    uint32_t ch       = p[0];
    uint32_t y_addr   = p[1];
    uint32_t uv_addr  = p[2];
    uint32_t out_jpeg = p[5];
    uint32_t w        = p[8];
    uint32_t h        = p[9];
    uint32_t y_str    = p[10];
    uint32_t uv_str   = p[11];
    uint32_t packed   = p[15];
    uint32_t sampling = p[17];

    /* Skip playback / decode invocations */
    if (out_jpeg == 0x10000000u) {
        if (w >= 3000u)
            g_telem.last_thumb_y = 0u;
        goto mirror_out;
    }

    /* Filter strictly to NV16 photo encode frames */
    if (ch != 0u || packed != 0u || sampling != 1u ||
        y_addr < 0x10000000u || uv_addr < 0x10000000u ||
        w < 16u || h < 8u || (w & 3u) != 0u) {
        goto mirror_out;
    }

    uint32_t va_mon = *(const volatile uint32_t *)LUT_VA_MON_VA;
    uint32_t va_id  = *(const volatile uint32_t *)LUT_VA_ID_VA;
    if (va_mon != 1u || va_id >= 5u)
        goto mirror_out;

    uint32_t lut_ptr = ((const volatile uint32_t *)LUT_SLOTS_PTR_VA)[va_id];
    if (lut_ptr < LUT_SLOT_MIN_VA || lut_ptr > LUT_SLOT_MAX_VA)
        goto mirror_out;
    if (*(const volatile uint32_t *)(lut_ptr | 0x80000000u) != LUT_BEEF_MAGIC)
        goto mirror_out;

    /* Deduplicate repeated embedded-thumbnail encodes for the same shot */
    if (w <= 320u) {
        if (g_telem.last_thumb_y == y_addr)
            goto mirror_out;
        g_telem.last_thumb_y = y_addr;
    }

    uint8_t mode = g_lut_mode;
    uint32_t h_now = hash_beef_blob(lut_ptr);
    if (!g_cache_valid || g_cache_ptr != lut_ptr || g_cache_hash != h_now || g_cache_mode != mode) {
        g_cache_is_bw = (uint8_t)prepare_lut_tables(lut_ptr, mode, g_lut_work);
        g_cache_ptr   = lut_ptr;
        g_cache_hash  = h_now;
        g_cache_mode  = mode;
        g_cache_valid = 1u;
    }

    int32_t dly_rc = 0x7FFFu;
    if (g_cache_is_bw) {
        apply_lut_nv16_bw(y_addr, uv_addr, w, h, y_str, uv_str, (const uint8_t *)g_lut_work);
    } else if (mode == 0u) {
        dly_rc = apply_lut_nv16_fast(y_addr, uv_addr, w, h, y_str, uv_str, g_lut_work);
    } else {
        dly_rc = apply_lut_nv16_lossless(y_addr, uv_addr, w, h, y_str, uv_str, g_lut_work);
    }

    g_telem.baked_count++;
    g_telem.last_w       = w;
    g_telem.last_h       = h;
    g_telem.last_y_addr  = y_addr;
    g_telem.last_va_id   = va_id;
    g_telem.last_lut_ptr = lut_ptr;
    g_telem.last_dly_rc  = (uint32_t)dly_rc;
    g_telem.last_is_bw   = g_cache_is_bw;

mirror_out:
    {
        volatile uint32_t *dst = (volatile uint32_t *)LUT_TELEM_VA;
        const uint32_t *src = (const uint32_t *)&g_telem;
        for (uint32_t i = 0u; i < sizeof(g_telem) / 4u; i++)
            dst[i] = src[i];
    }
}

__attribute__((naked))
static void feat_lut_trampoline(void)
{
    __asm__ volatile (
        ".thumb\n\t"
        "push  {r0, r1, r2, r3, ip, lr}\n\t"
        "mov   r1, lr\n\t"
        "bl    feat_lut_cdu_hook\n\t"
        "pop   {r0, r1, r2, r3, ip, lr}\n\t"
        "stmdb sp!, {r4, r5, r6, r7, r8, r9, lr}\n\t"
        "ldr   pc, 1f\n\t"
        ".balign 4\n"
        "1:\n\t"
        ".word 0x068243C5\n\t"
    );
}

/* ---- Encode Thumb-2 unconditional B.W (T4, ±16 MiB) -------------------- */
static int encode_thumb2_bw(uint32_t site, uint32_t target_va, uint16_t *out_h0, uint16_t *out_h1)
{
    int32_t delta = (int32_t)(target_va & ~1u) - (int32_t)(site + 4u);
    if (delta < -16777216 || delta > 16777214 || (delta & 1) != 0)
        return -1;
    uint32_t u  = (uint32_t)delta;
    uint32_t s  = (u >> 24) & 1u;
    uint32_t i1 = (u >> 23) & 1u;
    uint32_t i2 = (u >> 22) & 1u;
    uint32_t j1 = ((~i1) ^ s) & 1u;
    uint32_t j2 = ((~i2) ^ s) & 1u;
    *out_h0 = (uint16_t)(0xF000u | (s << 10) | ((u >> 12) & 0x3FFu));
    *out_h1 = (uint16_t)(0x9000u | (j1 << 13) | (j2 << 11) | ((u >> 1) & 0x7FFu));
    return 0;
}

/* ---- Anchor Inspection & Hook Install / Restore ------------------------ */
void feat_lut_inspect(lut_status_t *out)
{
    mem_zero(out, sizeof(*out));

    uint16_t h0 = *(const volatile uint16_t *)(LUT_HOOK_VA + 0u);
    uint16_t h1 = *(const volatile uint16_t *)(LUT_HOOK_VA + 2u);
    uint16_t n0 = *(const volatile uint16_t *)(LUT_HOOK_NEXT_VA + 0u);
    uint16_t n1 = *(const volatile uint16_t *)(LUT_HOOK_NEXT_VA + 2u);
    uint16_t pp = *(const volatile uint16_t *)LUT_PLAY_PREV_VA;
    uint16_t pl = *(const volatile uint16_t *)LUT_PLAY_VA;

    uint16_t exp_bw0 = 0u, exp_bw1 = 0u;
    int bw_ok = (encode_thumb2_bw(LUT_HOOK_VA, (uint32_t)feat_lut_trampoline, &exp_bw0, &exp_bw1) == 0);

    int hook_orig = (h0 == LUT_HOOK_ORIG_H0 && h1 == LUT_HOOK_ORIG_H1);
    int hook_ours = (bw_ok && h0 == exp_bw0 && h1 == exp_bw1);
    int next_ok   = (n0 == LUT_HOOK_NEXT_H0 && n1 == LUT_HOOK_NEXT_H1);
    int play_ok   = (pp == LUT_PLAY_PREV_ORIG && (pl == LUT_PLAY_ORIG || pl == LUT_PLAY_PATCH));

    if (!next_ok) {
        out->fail_addr = LUT_HOOK_NEXT_VA;
    } else if (!hook_orig && !hook_ours) {
        out->fail_addr = LUT_HOOK_VA;
    } else if (!play_ok) {
        out->fail_addr = LUT_PLAY_VA;
    } else if (!bw_ok) {
        out->fail_addr = LUT_HOOK_VA;
    } else {
        out->supported = 1u;
    }

    out->enabled      = (hook_ours && g_lut_enabled) ? 1u : 0u;
    out->mode         = g_lut_mode;
    out->playback_fix = (pl == LUT_PLAY_PATCH) ? 1u : 0u;

    uint32_t va_mon = *(const volatile uint32_t *)LUT_VA_MON_VA;
    uint32_t va_id  = *(const volatile uint32_t *)LUT_VA_ID_VA;
    out->va_mon = (va_mon == 1u) ? 1u : 0u;
    out->va_id  = (va_id < 5u) ? (uint8_t)va_id : 0u;

    const volatile uint32_t *ptrs = (const volatile uint32_t *)LUT_SLOTS_PTR_VA;
    for (uint32_t i = 0u; i < 5u; i++) {
        uint32_t p = ptrs[i];
        if (p >= LUT_SLOT_MIN_VA && p <= LUT_SLOT_MAX_VA &&
            *(const volatile uint32_t *)(p | 0x80000000u) == LUT_BEEF_MAGIC) {
            out->slot_valid[i] = 1u;
        }
    }

    out->baked_count = g_telem.baked_count;
    out->last_w      = g_telem.last_w;
    out->last_h      = g_telem.last_h;
}

int feat_lut_apply(const luminol_ctx_t *ctx, const luminol_cfg_t *cfg, lut_status_t *out_st)
{
    lut_status_t st;
    feat_lut_inspect(&st);
    if (!st.supported || !ctx || !ctx->patch_u16 || !cfg) {
        if (out_st) *out_st = st;
        return -1;
    }

    int want_enable = cfg->lut_enable ? 1 : 0;
    uint8_t want_mode = cfg->lut_mode ? 1u : 0u;
    int want_play_fix = (want_enable && cfg->lut_playback_fix == 0u) ? 1 : 0;

    if (!want_enable) {
        g_lut_enabled = 0u;
        g_hook_installed = 0u;
        ctx->patch_u16(LUT_HOOK_VA + 0u, LUT_HOOK_ORIG_H0);
        ctx->patch_u16(LUT_HOOK_VA + 2u, LUT_HOOK_ORIG_H1);
        ctx->patch_u16(LUT_PLAY_VA, LUT_PLAY_ORIG);
        __asm__ volatile ("dsb sy\nisb" ::: "memory");
        feat_lut_inspect(&st);
        if (out_st) *out_st = st;
        return (st.enabled == 0u && st.playback_fix == 0u) ? 0 : -2;
    }

    uint16_t bw0 = 0u, bw1 = 0u;
    if (encode_thumb2_bw(LUT_HOOK_VA, (uint32_t)feat_lut_trampoline, &bw0, &bw1) != 0)
        return -3;

    g_lut_mode = want_mode;
    g_cache_valid = 0u;
    g_lut_enabled = 1u;

    ctx->patch_u16(LUT_HOOK_VA + 0u, bw0);
    ctx->patch_u16(LUT_HOOK_VA + 2u, bw1);
    ctx->patch_u16(LUT_PLAY_VA, want_play_fix ? LUT_PLAY_PATCH : LUT_PLAY_ORIG);
    __asm__ volatile ("dsb sy\nisb" ::: "memory");
    g_hook_installed = 1u;

    feat_lut_inspect(&st);
    if (out_st) *out_st = st;
    return (st.enabled == 1u) ? 0 : -2;
}

/* ---- On-Camera 0x0001BEEF Slot Writer, Presets & .CUBE/.VLT Parser ----- */
static uint32_t get_slot_ptr_checked(uint32_t slot)
{
    if (slot < 1u || slot > 4u)
        return 0u; /* Protect stock Slot 0 (Vlog_709) */
    uint32_t p = ((const volatile uint32_t *)LUT_SLOTS_PTR_VA)[slot];
    if (p < LUT_SLOT_MIN_VA || p > LUT_SLOT_MAX_VA)
        return 0u;
    return p;
}

static void snapshot_slot_if_needed(uint32_t slot, uint32_t slot_va)
{
    if (slot < 1u || slot > 4u || g_slot_snap_valid[slot])
        return;
    mem_copy(g_slot_snap + (slot - 1u) * LUT_BEEF_BYTES,
             (const void *)(slot_va | 0x80000000u), LUT_BEEF_BYTES);
    g_slot_snap_valid[slot] = 1u;
}

static int commit_rgb9_to_slot(const luminol_ctx_t *ctx, uint32_t slot,
                               const uint8_t rgb6[729][3])
{
    uint32_t slot_va = get_slot_ptr_checked(slot);
    if (!slot_va)
        return -1;

    snapshot_slot_if_needed(slot, slot_va);

    /* Pack 729 6-bit RGB entries into exact 2,920-byte 0x0001BEEF hardware layout
     * using Panasonic's own 0x06E39EB4 octant map. Strictly writes bytes [0..2919],
     * NEVER touching +0xBFE eep_ow sector sentinel! */
    uint8_t beef[LUT_BEEF_BYTES];
    mem_zero(beef, sizeof(beef));
    *(uint32_t *)beef = LUT_BEEF_MAGIC;

    const uint16_t *idx_map = (const uint16_t *)LUT_IDX_MAP_VA;
    for (uint32_t g = 0u; g < 9u; g++) {
        for (uint32_t b = 0u; b < 9u; b++) {
            for (uint32_t r = 0u; r < 9u; r++) {
                uint32_t hw_flat = (g * 9u + b) * 9u + r;
                uint32_t tnum = idx_map[hw_flat * 2u + 0u];
                uint32_t idx  = idx_map[hw_flat * 2u + 1u];
                uint32_t off  = (uint32_t)k_beef_sub_off[tnum & 7u] + (idx << 2);
                if (off + 4u > LUT_BEEF_BYTES)
                    return -2;
                const uint8_t *c = rgb6[(r * 9u + g) * 9u + b];
                uint32_t r6 = c[0] & 0x3Fu;
                uint32_t g6 = c[1] & 0x3Fu;
                uint32_t b6 = c[2] & 0x3Fu;
                *(uint32_t *)(beef + off) = (g6 << 12) | (b6 << 6) | r6;
            }
        }
    }

    /* Write strictly 2,920 bytes to both cached & uncached coherence */
    volatile uint32_t *dst_nc = (volatile uint32_t *)(slot_va | 0x80000000u);
    const uint32_t *src32 = (const uint32_t *)beef;
    for (uint32_t i = 0u; i < LUT_BEEF_BYTES / 4u; i++)
        dst_nc[i] = src32[i];
    if (ctx && ctx->cache_flush)
        ctx->cache_flush((const void *)slot_va, LUT_BEEF_BYTES);
    __asm__ volatile ("dsb sy" ::: "memory");

    g_cache_valid = 0u;
    return (*(const volatile uint32_t *)(slot_va | 0x80000000u) == LUT_BEEF_MAGIC) ? 0 : -3;
}

/* Fixed-point Q16 helpers for built-in CINEWARM / BW_HC presets (matches Lumix_Tool!) */
static inline int32_t clamp_q16(int32_t v)
{
    if (v < 0) return 0;
    if (v > 65536) return 65536;
    return v;
}

static inline int32_t mul_q16(int32_t a, int32_t b)
{
    return (int32_t)(((int64_t)a * (int64_t)b) >> 16);
}

static inline int32_t vlog_scurve_q16(int32_t x)
{
    /* t = clamp01((x - 0.12) / 0.68); 1/0.68 in Q16 = 96376; return t*t*(3 - 2*t) */
    int32_t num = x - 7864; /* 0.12 * 65536 */
    int32_t t = (num <= 0) ? 0 : mul_q16(num, 96376);
    t = clamp_q16(t);
    int32_t t2 = mul_q16(t, t);
    return clamp_q16(mul_q16(t2, 196608 - (t << 1)));
}

static inline uint8_t q16_to_6bit(int32_t v)
{
    int32_t c = clamp_q16(v);
    int32_t r = (c * 63 + 32768) >> 16;
    if (r < 0) r = 0;
    if (r > 63) r = 63;
    return (uint8_t)r;
}

int feat_lut_write_preset(const luminol_ctx_t *ctx, uint32_t slot, uint32_t preset_id)
{
    uint8_t rgb6[729][3];
    for (uint32_t r = 0u; r < 9u; r++) {
        int32_t r0 = (int32_t)(r << 13); /* r/8 in Q16 */
        for (uint32_t g = 0u; g < 9u; g++) {
            int32_t g0 = (int32_t)(g << 13);
            for (uint32_t b = 0u; b < 9u; b++) {
                int32_t b0 = (int32_t)(b << 13);
                uint32_t di = (r * 9u + g) * 9u + b;
                if (preset_id == 1u) {
                    /* BW_HC: high-contrast monochrome S-curve */
                    int32_t lum = (19595 * r0 + 38470 * g0 + 7471 * b0) >> 16;
                    int32_t v = vlog_scurve_q16(lum);
                    int32_t v2 = mul_q16(v, v);
                    v = clamp_q16(mul_q16(v2, 196608 - (v << 1)));
                    uint8_t q = q16_to_6bit(v);
                    rgb6[di][0] = q;
                    rgb6[di][1] = q;
                    rgb6[di][2] = q;
                } else {
                    /* CINEWARM: Teal & Orange cinema look (matches vltConverter.mjs) */
                    int32_t rs = vlog_scurve_q16(r0);
                    int32_t gs = vlog_scurve_q16(g0);
                    int32_t bs = vlog_scurve_q16(b0);
                    int32_t lum = (19595 * rs + 38470 * gs + 7471 * bs) >> 16;
                    int32_t sh = clamp_q16(65536 - mul_q16(lum, 117965));          /* 1 - lum*1.8 */
                    int32_t hi = clamp_q16(mul_q16(lum - 22938, 104858));          /* (lum-0.35)*1.6 */
                    int32_t ro = mul_q16(rs, 75366) - mul_q16(sh, 14418) + mul_q16(hi, 18350);
                    int32_t go = mul_q16(gs, 66847) + mul_q16(sh, 3277)  + mul_q16(hi, 5243);
                    int32_t bo = mul_q16(bs, 55706) + mul_q16(sh, 18350) - mul_q16(hi, 20972);
                    rgb6[di][0] = q16_to_6bit(ro);
                    rgb6[di][1] = q16_to_6bit(go);
                    rgb6[di][2] = q16_to_6bit(bo);
                }
            }
        }
    }
    return commit_rgb9_to_slot(ctx, slot, rgb6);
}

int feat_lut_restore_slot(const luminol_ctx_t *ctx, uint32_t slot)
{
    uint32_t slot_va = get_slot_ptr_checked(slot);
    if (!slot_va || !g_slot_snap_valid[slot])
        return -1;
    volatile uint32_t *dst_nc = (volatile uint32_t *)(slot_va | 0x80000000u);
    const uint32_t *src32 = (const uint32_t *)(g_slot_snap + (slot - 1u) * LUT_BEEF_BYTES);
    for (uint32_t i = 0u; i < LUT_BEEF_BYTES / 4u; i++)
        dst_nc[i] = src32[i];
    if (ctx && ctx->cache_flush)
        ctx->cache_flush((const void *)slot_va, LUT_BEEF_BYTES);
    __asm__ volatile ("dsb sy" ::: "memory");
    g_cache_valid = 0u;
    return 0;
}

/* Parse a decimal number (float 0.0..1.0 OR 12-bit int 0..4095) into Q16 [0..65536].
 * Advances *pp past the number; returns 1 on success, 0 on failure. */
static int parse_lut_num_q16(const char **pp, int32_t *out_q16, int *saw_dot)
{
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    if (!*p) return 0;

    int neg = 0;
    if (*p == '-') { neg = 1; p++; }
    else if (*p == '+') { p++; }

    if (!((*p >= '0' && *p <= '9') || *p == '.'))
        return 0;

    uint32_t ipart = 0u;
    while (*p >= '0' && *p <= '9') {
        if (ipart < 100000u)
            ipart = ipart * 10u + (uint32_t)(*p - '0');
        p++;
    }

    uint32_t fpart = 0u;
    uint32_t fscale = 1u;
    int has_dot = 0;
    if (*p == '.') {
        has_dot = 1;
        p++;
        while (*p >= '0' && *p <= '9') {
            if (fscale < 10000u) {
                fpart = fpart * 10u + (uint32_t)(*p - '0');
                fscale *= 10u;
            }
            p++;
        }
    }
    /* Handle optional exponent (e.g. 1.2e-05 -> tiny, clamp safely) */
    int exp_val = 0;
    if (*p == 'e' || *p == 'E') {
        has_dot = 1;
        p++;
        int eneg = 0;
        if (*p == '-') { eneg = 1; p++; }
        else if (*p == '+') { p++; }
        while (*p >= '0' && *p <= '9') {
            if (exp_val < 100) exp_val = exp_val * 10 + (*p - '0');
            p++;
        }
        if (eneg) exp_val = -exp_val;
    }

    *pp = p;
    if (has_dot) *saw_dot = 1;

    int32_t q;
    if (has_dot || ipart <= 1u) {
        if (exp_val <= -5) {
            q = 0;
        } else {
            uint32_t ip_clamped = (ipart > 1000u) ? 1000u : ipart;
            uint32_t val = (ip_clamped << 16) + ((fpart << 16) / fscale);
            while (exp_val > 0 && val < 0x10000000u) { val *= 10u; exp_val--; }
            while (exp_val < 0) { val /= 10u; exp_val++; }
            q = (val > 65536u) ? 65536 : (int32_t)val;
        }
    } else {
        /* 12-bit integer .VLT format (0..4095) */
        uint32_t ip12 = (ipart > 4095u) ? 4095u : ipart;
        q = (int32_t)((ip12 << 16) / 4095u);
    }
    if (neg) q = -q;
    *out_q16 = clamp_q16(q);
    return 1;
}

typedef struct {
    uint32_t size;
    uint32_t step;       /* exact subsampling step if (size-1) % 8 == 0, else 0 */
    uint32_t entry_idx;
    uint32_t expected;
    int      saw_float;
    int      use_tmp_buf;
    uint8_t *tmp_rgb8;   /* optional 0x0F660000 buffer for non-power-of-two sizes */
    uint8_t  rgb6[729][3];
} lut_parser_t;

static int parse_lut_line(lut_parser_t *st, const char *line)
{
    while (*line == ' ' || *line == '\t') line++;
    if (!*line || *line == '#')
        return 0;

    /* Check LUT_3D_SIZE keyword (case-insensitive prefix) */
    if ((line[0] == 'L' || line[0] == 'l') &&
        (line[1] == 'U' || line[1] == 'u') &&
        (line[2] == 'T' || line[2] == 't') &&
        line[3] == '_' && line[4] == '3' &&
        (line[5] == 'D' || line[5] == 'd') &&
        line[6] == '_') {
        const char *p = line + 7;
        while (*p && *p != ' ' && *p != '\t') p++;
        while (*p == ' ' || *p == '\t') p++;
        uint32_t n = 0u;
        while (*p >= '0' && *p <= '9') {
            n = n * 10u + (uint32_t)(*p - '0');
            p++;
        }
        if (n >= 2u && n <= 65u) {
            st->size = n;
            st->expected = n * n * n;
            if (((n - 1u) & 7u) == 0u) {
                st->step = (n - 1u) >> 3; /* exact direct streaming for 9, 17, 33, 65! */
                st->use_tmp_buf = 0;
            } else if (n <= 36u) {
                st->step = 0u;
                st->use_tmp_buf = 1;
                st->tmp_rgb8 = (uint8_t *)0x0F660000u;
            } else {
                return -4;
            }
        }
        return 0;
    }

    /* Skip non-numeric header lines (TITLE, DOMAIN_MIN, DOMAIN_MAX, etc.) */
    if (!((*line >= '0' && *line <= '9') || *line == '-' || *line == '+' || *line == '.'))
        return 0;

    if (st->size < 2u || st->entry_idx >= st->expected)
        return 0;

    const char *p = line;
    int32_t rq, gq, bq;
    if (!parse_lut_num_q16(&p, &rq, &st->saw_float) ||
        !parse_lut_num_q16(&p, &gq, &st->saw_float) ||
        !parse_lut_num_q16(&p, &bq, &st->saw_float)) {
        return 0;
    }

    uint32_t idx = st->entry_idx++;
    uint32_t n = st->size;
    if (st->step > 0u) {
        /* R-fastest order: idx = (bi * n + gi) * n + ri */
        uint32_t ri = idx % n;
        uint32_t t  = idx / n;
        uint32_t gi = t % n;
        uint32_t bi = t / n;
        if ((ri % st->step) == 0u && (gi % st->step) == 0u && (bi % st->step) == 0u) {
            uint32_t r9 = ri / st->step;
            uint32_t g9 = gi / st->step;
            uint32_t b9 = bi / st->step;
            if (r9 < 9u && g9 < 9u && b9 < 9u) {
                uint32_t di = (r9 * 9u + g9) * 9u + b9;
                st->rgb6[di][0] = q16_to_6bit(rq);
                st->rgb6[di][1] = q16_to_6bit(gq);
                st->rgb6[di][2] = q16_to_6bit(bq);
            }
        }
    } else if (st->use_tmp_buf && st->tmp_rgb8) {
        uint8_t *dst = st->tmp_rgb8 + idx * 3u;
        dst[0] = (uint8_t)((rq * 255 + 32768) >> 16);
        dst[1] = (uint8_t)((gq * 255 + 32768) >> 16);
        dst[2] = (uint8_t)((bq * 255 + 32768) >> 16);
    }
    return 0;
}

static void resample_tmp_to_rgb6(lut_parser_t *st)
{
    uint32_t n = st->size;
    uint32_t max_i = n - 1u;
    for (uint32_t r = 0u; r < 9u; r++) {
        uint32_t rx_fp = (r * max_i) << 13; /* (r/8)*max_i in Q16 */
        uint32_t r0 = rx_fp >> 16;
        uint32_t fr = rx_fp & 0xFFFFu;
        if (r0 >= max_i) { r0 = max_i - 1u; fr = 65536u; }
        for (uint32_t g = 0u; g < 9u; g++) {
            uint32_t gx_fp = (g * max_i) << 13;
            uint32_t g0 = gx_fp >> 16;
            uint32_t fg = gx_fp & 0xFFFFu;
            if (g0 >= max_i) { g0 = max_i - 1u; fg = 65536u; }
            for (uint32_t b = 0u; b < 9u; b++) {
                uint32_t bx_fp = (b * max_i) << 13;
                uint32_t b0 = bx_fp >> 16;
                uint32_t fb = bx_fp & 0xFFFFu;
                if (b0 >= max_i) { b0 = max_i - 1u; fb = 65536u; }

                const uint8_t *c000 = st->tmp_rgb8 + (((b0 * n + g0) * n + r0) * 3u);
                const uint8_t *c100 = st->tmp_rgb8 + (((b0 * n + g0) * n + (r0 + 1u)) * 3u);
                const uint8_t *c010 = st->tmp_rgb8 + (((b0 * n + (g0 + 1u)) * n + r0) * 3u);
                const uint8_t *c110 = st->tmp_rgb8 + (((b0 * n + (g0 + 1u)) * n + (r0 + 1u)) * 3u);
                const uint8_t *c001 = st->tmp_rgb8 + ((((b0 + 1u) * n + g0) * n + r0) * 3u);
                const uint8_t *c101 = st->tmp_rgb8 + ((((b0 + 1u) * n + g0) * n + (r0 + 1u)) * 3u);
                const uint8_t *c011 = st->tmp_rgb8 + ((((b0 + 1u) * n + (g0 + 1u)) * n + r0) * 3u);
                const uint8_t *c111 = st->tmp_rgb8 + ((((b0 + 1u) * n + (g0 + 1u)) * n + (r0 + 1u)) * 3u);

                uint32_t di = (r * 9u + g) * 9u + b;
                for (uint32_t ch = 0u; ch < 3u; ch++) {
                    uint32_t c00 = ((uint32_t)c000[ch] * (65536u - fr) + (uint32_t)c100[ch] * fr) >> 8;
                    uint32_t c10 = ((uint32_t)c010[ch] * (65536u - fr) + (uint32_t)c110[ch] * fr) >> 8;
                    uint32_t c01 = ((uint32_t)c001[ch] * (65536u - fr) + (uint32_t)c101[ch] * fr) >> 8;
                    uint32_t c11 = ((uint32_t)c011[ch] * (65536u - fr) + (uint32_t)c111[ch] * fr) >> 8;
                    uint32_t c0  = (c00 * (65536u - fg) + c10 * fg) >> 16;
                    uint32_t c1  = (c01 * (65536u - fg) + c11 * fg) >> 16;
                    uint32_t v8  = (c0 * (65536u - fb) + c1 * fb) >> 24;
                    uint32_t v6  = (v8 * 63u + 127u) / 255u;
                    if (v6 > 63u) v6 = 63u;
                    st->rgb6[di][ch] = (uint8_t)v6;
                }
            }
        }
    }
}

int feat_lut_load_mem_to_slot(const luminol_ctx_t *ctx, uint32_t slot,
                              const uint8_t *data, uint32_t len)
{
    if (!data || len < 32u || slot < 1u || slot > 4u)
        return -1;

    /* Fast path: raw pre-encoded 2,920-byte 0x0001BEEF binary */
    if (len == LUT_BEEF_BYTES && *(const uint32_t *)data == LUT_BEEF_MAGIC) {
        uint32_t slot_va = get_slot_ptr_checked(slot);
        if (!slot_va) return -2;
        snapshot_slot_if_needed(slot, slot_va);
        volatile uint32_t *dst_nc = (volatile uint32_t *)(slot_va | 0x80000000u);
        const uint32_t *src32 = (const uint32_t *)data;
        for (uint32_t i = 0u; i < LUT_BEEF_BYTES / 4u; i++)
            dst_nc[i] = src32[i];
        if (ctx && ctx->cache_flush)
            ctx->cache_flush((const void *)slot_va, LUT_BEEF_BYTES);
        __asm__ volatile ("dsb sy" ::: "memory");
        g_cache_valid = 0u;
        return 0;
    }

    lut_parser_t st;
    mem_zero(&st, sizeof(st));

    char line[128];
    uint32_t lp = 0u;
    for (uint32_t i = 0u; i < len; i++) {
        char ch = (char)data[i];
        if (ch == '\r' || ch == '\n') {
            line[lp] = '\0';
            if (lp > 0u) {
                int rc = parse_lut_line(&st, line);
                if (rc < 0) return rc;
            }
            lp = 0u;
        } else if (lp + 1u < sizeof(line)) {
            line[lp++] = ch;
        }
    }
    if (lp > 0u) {
        line[lp] = '\0';
        int rc = parse_lut_line(&st, line);
        if (rc < 0) return rc;
    }

    if (st.size < 2u || st.entry_idx != st.expected)
        return -5;
    if (st.use_tmp_buf)
        resample_tmp_to_rgb6(&st);

    return commit_rgb9_to_slot(ctx, slot, st.rgb6);
}

int feat_lut_load_sd_to_slot(const luminol_ctx_t *ctx, uint32_t slot)
{
    if (slot < 1u || slot > 4u)
        return -1;

    /* Optional QEMU-only staging fallback (never active on real HW drive 0/1) */
    const volatile qemu_stage_ext_t *qs = (const volatile qemu_stage_ext_t *)QEMU_STAGE_VA;
    if (ctx && (ctx->drive == 0xFFu || ctx->drive == 0xFFFFu) &&
        qs->magic == QEMU_STAGE_MAGIC && qs->lut_ptr != 0u && qs->lut_len >= 32u) {
        return feat_lut_load_mem_to_slot(ctx, slot, (const uint8_t *)qs->lut_ptr, qs->lut_len);
    }

    if (!ctx || !ctx->file_open || !ctx->file_read || !ctx->file_close)
        return -1;

    /* Probe LUMINOL\LUT\SET<slot>.{CUBE,CUB,VLT}, fallback CUSTOM.{CUBE,CUB,VLT} */
    char paths[6][32] = {
        "LUMINOL\\LUT\\SET0.CUBE",
        "LUMINOL\\LUT\\SET0.CUB",
        "LUMINOL\\LUT\\SET0.VLT",
        "LUMINOL\\LUT\\CUSTOM.CUBE",
        "LUMINOL\\LUT\\CUSTOM.CUB",
        "LUMINOL\\LUT\\CUSTOM.VLT",
    };
    paths[0][15] = (char)('0' + slot);
    paths[1][15] = (char)('0' + slot);
    paths[2][15] = (char)('0' + slot);

    s5_file_t f;
    int opened = 0;
    for (int i = 0; i < 6; i++) {
        if (ui_sd_open(ctx, &f, paths[i], 0) >= 0) {
            opened = 1;
            break;
        }
    }
    if (!opened)
        return -10;

    lut_parser_t st;
    mem_zero(&st, sizeof(st));
    char line[128];
    uint32_t lp = 0u;
    int err = 0;

    for (;;) {
        uint32_t nr = ctx->file_read(&f, g_lut_io_buf, sizeof(g_lut_io_buf));
        if (nr >= 0x80000000u || nr == 0u)
            break;
        for (uint32_t i = 0u; i < nr; i++) {
            char ch = (char)g_lut_io_buf[i];
            if (ch == '\r' || ch == '\n') {
                line[lp] = '\0';
                if (lp > 0u) {
                    err = parse_lut_line(&st, line);
                    if (err < 0) break;
                }
                lp = 0u;
            } else if (lp + 1u < sizeof(line)) {
                line[lp++] = ch;
            }
        }
        if (err < 0) break;
    }
    ctx->file_close(&f);

    if (err < 0)
        return err;
    if (lp > 0u) {
        line[lp] = '\0';
        err = parse_lut_line(&st, line);
        if (err < 0) return err;
    }
    if (st.size < 2u || st.entry_idx != st.expected)
        return -5;
    if (st.use_tmp_buf)
        resample_tmp_to_rgb6(&st);

    return commit_rgb9_to_slot(ctx, slot, st.rgb6);
}

/* ---- Interactive 3D LUT Direct Settings & Slot Loader UI --------------- */
static void render_lut_ui(const lut_status_t *st, const luminol_cfg_t *cfg,
                          int sel, uint32_t target_slot, uint32_t src_idx, const char *msg)
{
    static const char *const src_labels[4] = { "SD FILE", "CINEWARM", "BW_HC", "RESTORE" };

    ui_draw_chrome(NULL, NULL, NULL);

    /* Status Card (y=88..214) */
    ui_fill_rect(36u, 88u, 888u, 126u, COL_PANEL);
    ui_draw_border(36u, 88u, 888u, 126u, COL_BORDER);

    uint32_t st_col = !st->supported ? COL_RED : (st->enabled ? COL_GREEN : COL_SLATE);
    ui_fill_rect(724u, 102u, 182u, 36u, st_col);

    /* 5 Interactive rows (y=232 + i*62) */
    for (int i = 0; i < 5; i++) {
        uint32_t y = 232u + (uint32_t)i * 62u;
        ui_fill_rect(36u, y, 888u, 50u, (i == sel) ? COL_ROW_SEL : COL_PANEL);
        if (i == sel)
            ui_fill_rect(36u, y, 6u, 50u, COL_ACCENT);

        uint32_t bcol = COL_SLATE;
        if (i == 0) bcol = cfg->lut_enable ? COL_GREEN : COL_SLATE;
        else if (i == 1) bcol = COL_ACCENT;
        else if (i == 2) bcol = (cfg->lut_playback_fix == 0u) ? COL_GREEN : COL_AMBER;
        else if (i == 3) bcol = st->slot_valid[target_slot] ? COL_ACCENT : COL_SLATE;
        else bcol = (src_idx == 3u) ? COL_AMBER : COL_GREEN;
        ui_fill_rect(706u, y + 7u, 200u, 36u, bcol);
    }

    ui_fdl_frame_t fdl;
    if (ui_fdl_begin(&fdl)) {
        ui_fdl_text(32, 20, 32, COL_ACCENT, "LUT \xE7\x9B\xB4\xE5\x87\xBA  3D LUT Direct");
        ui_fdl_text(740, 26, 22, COL_TXT_DIM, "JPEG / RAW+JPG");

        char line[96];
        char *p = str_append(line, line + sizeof(line), "V-Log View Assist: ");
        p = str_append(p, line + sizeof(line), st->va_mon ? "ON  " : "OFF ");
        p = str_append(p, line + sizeof(line), " Active Slot: ");
        p = str_append(p, line + sizeof(line), k_slot_labels[st->va_id]);
        p = str_append(p, line + sizeof(line), st->slot_valid[st->va_id] ? " (0xBEEF OK)" : " (Empty)");
        ui_fdl_text(54, 102, 21, st->va_mon ? COL_GREEN : COL_TXT_HI, line);

        p = str_append(line, line + sizeof(line), "Anchors: ");
        p = str_append(p, line + sizeof(line), st->supported ? "4/4 MC801 V2.90 OK" : "MISMATCH");
        p = str_append(p, line + sizeof(line), "   Baked Shots: ");
        p = str_append_u32(p, line + sizeof(line), st->baked_count);
        if (st->baked_count > 0u) {
            p = str_append(p, line + sizeof(line), " (");
            p = str_append_u32(p, line + sizeof(line), st->last_w);
            p = str_append(p, line + sizeof(line), "x");
            p = str_append_u32(p, line + sizeof(line), st->last_h);
            p = str_append(p, line + sizeof(line), ")");
        }
        ui_fdl_text(54, 138, 20, st->supported ? COL_TXT_DIM : COL_RED, line);

        ui_fdl_text(54, 174, 19, COL_TXT_DIM,
                    "SD Path: a:\\LUMINOL\\LUT\\SET1..4.CUBE/.VLT  (RAW .RW2 stays clean V-Log)");

        ui_fdl_text(740, 109, 21, COL_BG,
                    !st->supported ? "UNSUPPORTED" : (st->enabled ? "ACTIVE" : "STOCK"));

        /* Row 0 */
        ui_fdl_text(58, 244, 24, (sel == 0) ? COL_TXT_HI : COL_TXT_DIM,
                    "LUT \xE7\x9B\xB4\xE5\x87\xBA\xE5\xBC\x80\xE5\x85\xB3 / Enable LUT Direct");
        ui_fdl_text(736, 247, 21, COL_BG, cfg->lut_enable ? "ON" : "OFF");

        /* Row 1 */
        ui_fdl_text(58, 306, 24, (sel == 1) ? COL_TXT_HI : COL_TXT_DIM,
                    "\xE6\xB8\xB2\xE6\x9F\x93\xE5\xBC\x95\xE6\x93\x8E / Render Engine");
        ui_fdl_text(722, 309, 20, COL_BG,
                    (cfg->lut_mode == 0u) ? "FAST YUV" : "LOSSLESS");

        /* Row 2 */
        ui_fdl_text(58, 368, 24, (sel == 2) ? COL_TXT_HI : COL_TXT_DIM,
                    "\xE5\x9B\x9E\xE6\x94\xBE\xE9\x98\xB2\xE4\xBA\x8C\xE6\xAC\xA1\xE5\x8F\xA0\xE5\x8A\xA0 / Playback Fix");
        ui_fdl_text(736, 371, 21, COL_BG,
                    (cfg->lut_playback_fix == 0u) ? "ON" : "OFF");

        /* Row 3 */
        ui_fdl_text(58, 430, 24, (sel == 3) ? COL_TXT_HI : COL_TXT_DIM,
                    "\xE5\xAF\xBC\xE5\x85\xA5\xE7\x9B\xAE\xE6\xA0\x87\xE6\xA7\xBD\xE4\xBD\x8D / Target LUT Slot");
        p = str_append(line, line + sizeof(line), k_slot_labels[target_slot]);
        str_append(p, line + sizeof(line), st->slot_valid[target_slot] ? " [OK]" : " [--]");
        ui_fdl_text(726, 433, 20, COL_BG, line);

        /* Row 4 */
        ui_fdl_text(58, 492, 24, (sel == 4) ? COL_TXT_HI : COL_TXT_DIM,
                    "\xE5\x86\x99\xE5\x85\xA5 LUT \xE5\x88\xB0\xE6\xA7\xBD\xE4\xBD\x8D / Load LUT -> Slot");
        ui_fdl_text(726, 495, 20, COL_BG, src_labels[src_idx & 3u]);

        if (msg && msg[0]) {
            ui_fdl_text(32, (int32_t)LCD_H - 38, 20, COL_ACCENT, msg);
        } else {
            ui_fdl_text(32, (int32_t)LCD_H - 38, 19, COL_TXT_DIM,
                        "UP/DN:Select  L/R:Option  SET:Toggle/Load  BACK:Return");
        }
    }
    ui_fdl_end_sync(&fdl, COL_PANEL);
}

int feat_lut_ui(const luminol_ctx_t *ctx, luminol_cfg_t *cfg)
{
    lut_status_t st;
    feat_lut_inspect(&st);
    int sel = 0;
    uint32_t target_slot = 1u; /* SET1..SET4 (1..4) */
    uint32_t src_idx = 0u;     /* 0=SD FILE, 1=CINEWARM, 2=BW_HC, 3=RESTORE */
    int changed = 0;
    const char *msg = "Turn ON V-Log View Assist (Monitor) & shoot V-Log JPEG / RAW+FINE.";

    ui_wait_release(BTN_SET | BTN_RIGHT);
    uint32_t prev = ui_poll_buttons();
    render_lut_ui(&st, cfg, sel, target_slot, src_idx, msg);

    for (;;) {
        if (ui_power_switch_is_off())
            break;
        ui_sleep_ticks(2u);
        if (ui_power_switch_is_off())
            break;

        uint32_t now = ui_poll_buttons();
        uint32_t edge = now & ~prev;
        prev = now;
        if (!edge)
            continue;

        msg = NULL;
        if (edge & BTN_BACK) {
            break;
        } else if (edge & BTN_UP) {
            sel = (sel + 4) % 5;
        } else if (edge & BTN_DOWN) {
            sel = (sel + 1) % 5;
        } else if (edge & (BTN_LEFT | BTN_RIGHT | BTN_SET)) {
            if (sel == 0) {
                cfg->lut_enable ^= 1u;
                int rc = feat_lut_apply(ctx, cfg, &st);
                if (rc == 0) {
                    changed = 1;
                    msg = cfg->lut_enable ? "LUT Direct ACTIVE (0x068243C0 hooked)!"
                                          : "LUT Direct OFF (stock 0x068243C0 restored).";
                } else {
                    cfg->lut_enable ^= 1u;
                    msg = "Firmware anchor mismatch — hook aborted safely.";
                }
            } else if (sel == 1) {
                cfg->lut_mode ^= 1u;
                changed = 1;
                if (cfg->lut_enable)
                    feat_lut_apply(ctx, cfg, &st);
                else
                    feat_lut_inspect(&st);
                msg = (cfg->lut_mode == 0u) ? "Engine: FAST Direct YUV (9x9x33, ~0.8s/24MP)."
                                            : "Engine: LOSSLESS RGB Tetrahedral (exact 9^3).";
            } else if (sel == 2) {
                cfg->lut_playback_fix ^= 1u;
                changed = 1;
                if (cfg->lut_enable)
                    feat_lut_apply(ctx, cfg, &st);
                else
                    feat_lut_inspect(&st);
                msg = (cfg->lut_playback_fix == 0u) ? "Playback Fix ON (prevents double-LUT in playback)."
                                                    : "Playback Fix OFF (stock View Assist playback).";
            } else if (sel == 3) {
                if (edge & BTN_LEFT)
                    target_slot = (target_slot <= 1u) ? 4u : (target_slot - 1u);
                else
                    target_slot = (target_slot >= 4u) ? 1u : (target_slot + 1u);
                feat_lut_inspect(&st);
            } else if (sel == 4) {
                if (edge & BTN_LEFT) {
                    src_idx = (src_idx + 3u) & 3u;
                } else if (edge & BTN_RIGHT) {
                    src_idx = (src_idx + 1u) & 3u;
                } else if (edge & BTN_SET) {
                    int rc;
                    if (src_idx == 0u) {
                        rc = feat_lut_load_sd_to_slot(ctx, target_slot);
                        msg = (rc == 0) ? "Loaded SD .CUBE/.VLT -> 0xBEEF slot OK!"
                            : (rc == -10) ? "Not found: LUMINOL\\LUT\\SET1..4.CUBE/.VLT"
                            : "Invalid .CUBE/.VLT file format.";
                    } else if (src_idx == 1u) {
                        rc = feat_lut_write_preset(ctx, target_slot, 0u);
                        msg = (rc == 0) ? "Wrote preset CINEWARM -> target slot OK!"
                                        : "Slot write failed (pointer range check).";
                    } else if (src_idx == 2u) {
                        rc = feat_lut_write_preset(ctx, target_slot, 1u);
                        msg = (rc == 0) ? "Wrote preset BW_HC -> target slot OK!"
                                        : "Slot write failed (pointer range check).";
                    } else {
                        rc = feat_lut_restore_slot(ctx, target_slot);
                        msg = (rc == 0) ? "Restored slot to pre-Luminol snapshot."
                                        : "No snapshot saved for this slot yet.";
                    }
                    feat_lut_inspect(&st);
                }
            }
        }
        render_lut_ui(&st, cfg, sel, target_slot, src_idx, msg);
    }
    ui_wait_release(BTN_BACK | BTN_SET);
    return changed;
}

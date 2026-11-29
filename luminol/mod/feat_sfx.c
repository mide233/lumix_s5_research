/* feat_sfx.c — 28-slot Custom WAV/PCM Camera Sound Effects Manager.
 *
 * Reference: playground/Lumix_Tool/app/{python/s5focus.py, memory.mjs,
 * src/tools/sounds/catalog.js}.
 *
 * Features:
 *   - Fixes sound table stride to exact 32 bytes (8 x u32, size @ +0x14, addr @ +0x04).
 *   - Snapshots all 28 stock entries at boot for lossless single/all restore.
 *   - Built-in RIFF/WAVE parser: 16-bit mono/stereo downmix + linear resampler to
 *     44,100 Hz mono s16le (capped at 3.0 s = 132,300 samples = 264,600 bytes).
 *   - Guarded 1 KiB-aligned LMXTSLOT allocator inside [0x8F000000, 0x8F800000) with
 *     2,048-byte zero silent DMA tail, avoiding every registered Luminol region
 *     (LUT work/snap, stack, diag, wallpaper) and all live slots.
 *   - Supports per-slot a:\LUMINOL\SFX\XX.WAV with automatic fallback to CUSTOM.WAV.
 */
#include <stddef.h>
#include "feat_sfx.h"
#include "feat_mem_diag.h"
#include "ui_gfx.h"

#define LMXT_MAGIC_LO       0x54584D4Cu /* "LMXT" */
#define LMXT_MAGIC_HI       0x544F4C53u /* "SLOT" */
#define LMXT_HDR_SIZE       16u
#define LMXT_TAIL_BYTES     2048u
#define SFX_TARGET_RATE     44100u
#define SFX_MAX_SAMPLES     (3u * SFX_TARGET_RATE) /* 132,300 samples */
#define SFX_MAX_WAV_READ    (1024u * 1024u)        /* 1 MiB max WAV read from SD */

/* Temporary staging area for SD WAV reads (reuses upper scratch transiently if free,
 * or 64 KiB streaming chunked reader — here we use a safe 4 KiB chunk buffer in BSS
 * for WAV streaming so ZERO large temp RAM is needed!). */
static uint8_t          g_wav_chunk[4096];
static s5_sound_entry_t g_stock_tbl[SOUND_SLOT_COUNT];
static uint8_t          g_stock_saved;

typedef void (*sound_play_fn)(uint32_t id, uint32_t arg);

/* Common-first display order matching Lumix_Tool catalog.js */
static const uint8_t k_slot_order[SOUND_SLOT_COUNT] = {
    1, 20, 21, 22, 11, 12, 13, 0, 2, 3,
    14, 15, 16, 17, 18, 19, 24, 8, 10, 9, 4, 5, 6, 7, 27, 23, 25, 26
};

static const char *const k_slot_names[SOUND_SLOT_COUNT] = {
    "\xE8\x87\xAA\xE6\x8B\x8D\xE5\x80\x92\xE8\xAE\xA1\xE6\x97\xB6 / Self-Timer",       /* 0 */
    "\xE5\xAF\xB9\xE7\x84\xA6\xE6\x8F\x90\xE7\xA4\xBA\xE9\x9F\xB3 1 / AF Beep 1",       /* 1 */
    "\xE5\xAF\xB9\xE7\x84\xA6\xE6\x8F\x90\xE7\xA4\xBA\xE9\x9F\xB3 2 / AF Beep 2",       /* 2 */
    "\xE5\xAF\xB9\xE7\x84\xA6\xE6\x8F\x90\xE7\xA4\xBA\xE9\x9F\xB3 3 / AF Beep 3",       /* 3 */
    "\xE6\x93\x8D\xE4\xBD\x9C\xE8\xAD\xA6\xE5\x91\x8A\xE9\x9F\xB3 / Alert Beep",        /* 4 */
    "\xE6\x8B\x8D\xE6\x91\x84\xE7\x8A\xB6\xE6\x80\x81\xE9\x95\xBF\xE9\x9F\xB3 / Status",/* 5 */
    "\xE5\xBD\x95\xE5\x88\xB6\xE5\xA4\x9A\xE8\x84\x89\xE5\x86\xB2 / Rec Multi",         /* 6 */
    "\xE9\x95\xBF\xE8\xAD\xA6\xE6\x8A\xA5\xE5\xAE\x8C\xE6\x88\x90 / Long Done",         /* 7 */
    "\xE7\x9F\xAD\xE5\x8D\x95\xE6\xBB\xB4 / Short Single",                              /* 8 */
    "\xE9\x95\xBF\xE5\x8D\x95\xE6\xBB\xB4 / Long Single",                               /* 9 */
    "\xE5\x8F\x8C\xE6\xBB\xB4\xE7\xBB\x93\xE6\x9D\x9F / Double End",                    /* 10 */
    "\xE7\x94\xB5\xE5\xAD\x90\xE5\xBF\xAB\xE9\x97\xA8\xE8\xBF\x9E\xE6\x8B\x8D 1 / Burst1", /* 11 */
    "\xE7\x94\xB5\xE5\xAD\x90\xE5\xBF\xAB\xE9\x97\xA8\xE8\xBF\x9E\xE6\x8B\x8D 2 / Burst2", /* 12 */
    "\xE7\x94\xB5\xE5\xAD\x90\xE5\xBF\xAB\xE9\x97\xA8\xE8\xBF\x9E\xE6\x8B\x8D 3 / Burst3", /* 13 */
    "\xE7\x94\xB5\xE5\xAD\x90\xE6\x85\xA2\xE9\x97\xA8\xE5\xBC\x80 1 / Bulb Open 1",     /* 14 */
    "\xE7\x94\xB5\xE5\xAD\x90\xE6\x85\xA2\xE9\x97\xA8\xE5\xBC\x80 2 / Bulb Open 2",     /* 15 */
    "\xE7\x94\xB5\xE5\xAD\x90\xE6\x85\xA2\xE9\x97\xA8\xE5\xBC\x80 3 / Bulb Open 3",     /* 16 */
    "\xE7\x94\xB5\xE5\xAD\x90\xE6\x85\xA2\xE9\x97\xA8\xE9\x97\xAD 1 / Bulb Close 1",    /* 17 */
    "\xE7\x94\xB5\xE5\xAD\x90\xE6\x85\xA2\xE9\x97\xA8\xE9\x97\xAD 2 / Bulb Close 2",    /* 18 */
    "\xE7\x94\xB5\xE5\xAD\x90\xE6\x85\xA2\xE9\x97\xA8\xE9\x97\xAD 3 / Bulb Close 3",    /* 19 */
    "\xE7\x94\xB5\xE5\xAD\x90\xE5\xBF\xAB\xE9\x97\xA8\xE5\x8D\x95\xE5\xBC\xA0 1 / E-Shut1", /* 20 */
    "\xE7\x94\xB5\xE5\xAD\x90\xE5\xBF\xAB\xE9\x97\xA8\xE5\x8D\x95\xE5\xBC\xA0 2 / E-Shut2", /* 21 */
    "\xE7\x94\xB5\xE5\xAD\x90\xE5\xBF\xAB\xE9\x97\xA8\xE5\x8D\x95\xE5\xBC\xA0 3 / E-Shut3", /* 22 */
    "\xE6\x9E\x81\xE7\x9F\xAD\xE6\xBB\xB4\xE7\xAD\x94 / Short Click",                   /* 23 */
    "\xE5\xAE\x9A\xE6\x97\xB6\xE9\x97\xB4\xE6\xAD\x87\xE9\x9F\xB3 / Interval",          /* 24 */
    "\xE5\xA4\x87\xE7\x94\xA8\xE6\x8F\x90\xE7\xA4\xBA\xE9\x9F\xB3 #25 / Reserved",      /* 25 */
    "\xE5\xA4\x87\xE7\x94\xA8\xE9\x95\xBF\xE9\x9F\xB3 #26 / Reserved Long",             /* 26 */
    "\xE6\x8C\x81\xE7\xBB\xAD\xE5\xBE\xAA\xE7\x8E\xAF\xE8\xAD\xA6\xE6\x8A\xA5 / Loop",  /* 27 */
};

static inline uint16_t rd_u16le(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t rd_u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t round_up_1k(uint32_t v)
{
    return (v + SCRATCH_BLOCK_SIZE - 1u) & ~(SCRATCH_BLOCK_SIZE - 1u);
}

static int slot_is_custom(uint32_t idx)
{
    if (idx >= SOUND_SLOT_COUNT)
        return 0;
    const volatile s5_sound_entry_t *tbl = (const volatile s5_sound_entry_t *)SOUND_TABLE_VA;
    uint32_t phys = (tbl[idx].addr & 0x7FFFFFFFu) | 0x80000000u;
    return (phys >= SCRATCH_PHYS_START && phys < SCRATCH_PHYS_END);
}

void feat_sfx_init(void)
{
    if (g_stock_saved)
        return;
    const volatile s5_sound_entry_t *tbl = (const volatile s5_sound_entry_t *)SOUND_TABLE_VA;
    for (uint32_t i = 0u; i < SOUND_SLOT_COUNT; i++) {
        s5_sound_entry_t e;
        e.id      = tbl[i].id;
        e.addr    = tbl[i].addr;
        e.addr2   = tbl[i].addr2;
        e.pad0    = tbl[i].pad0;
        e.pad1    = tbl[i].pad1;
        e.size    = tbl[i].size;
        e.cfg_ptr = tbl[i].cfg_ptr;
        e.flags   = tbl[i].flags;
        g_stock_tbl[i] = e;
    }
    g_stock_saved = 1u;
}

/* Focus Beep Mute.
 *
 * Real-hardware history (2026-11-29, twice):
 *   1) Zeroing only entry.size left a valid entry.addr -> zero-length PCM DMA
 *      that never completes -> UI froze on returning to the official menu.
 *   2) Clearing addr AND size did not help: the official play wrapper
 *      (0x0647994C) translates the table VA through the MMU (0x064A1F88) and
 *      programs it straight into the audio DMA descriptor, so addr = 0 means
 *      "DMA from physical 0" -- a bus fault, not silence.
 *
 * The only state that is always safe is a *fully valid* entry pointing at real
 * silent PCM with its original length, so the DMA still runs a normal
 * transaction and simply plays zeros.  Both muted slots share one 64 KiB
 * zero-filled region (registered in k_lmn_regions, 0x8F1E0000..0x8F1F0000,
 * directly below the Luminol stack); the largest beep is 28,928 B (ids 1..3
 * are played at 2x their table length). */
#define SFX_SILENCE_VA   0x0F1E0000u
#define SFX_SILENCE_BYTES (64u * 1024u)
#define MUTE_SLOTS 2u

static uint32_t g_mute_addr[MUTE_SLOTS];
static uint32_t g_muted;

/* Data-only D-cache clean (no ICIALLUIS broadcast: doing that from the UI task
 * trips the official system-error path).  The audio DMA reads physical memory,
 * so the table words must be written back before the sound task can see them. */
static void sfx_dcache_clean(uint32_t addr, uint32_t len)
{
    uint32_t p = addr & ~63u;
    uint32_t end = addr + len;
    while (p < end) {
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(p) : "memory");
        p += 64u;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static void sfx_table_clean(uint32_t idx)
{
    sfx_dcache_clean((uint32_t)&((volatile s5_sound_entry_t *)SOUND_TABLE_VA)[idx],
                     sizeof(s5_sound_entry_t));
}

void feat_sfx_apply_mute(int mute)
{
    feat_sfx_init();
    volatile s5_sound_entry_t *tbl = (volatile s5_sound_entry_t *)SOUND_TABLE_VA;
    if (mute && !g_muted) {
        volatile uint8_t *sil = (volatile uint8_t *)SFX_SILENCE_VA;
        for (uint32_t i = 0u; i < SFX_SILENCE_BYTES; i++)
            sil[i] = 0u;
        sfx_dcache_clean(SFX_SILENCE_VA, SFX_SILENCE_BYTES);
        for (uint32_t i = 0u; i < MUTE_SLOTS; i++) {
            /* Keep size: a zero length would wedge the completion timer. */
            g_mute_addr[i] = tbl[i].addr;
            tbl[i].addr = SFX_SILENCE_VA;
            sfx_table_clean(i);
        }
        g_muted = 1u;
    } else if (!mute && g_muted) {
        for (uint32_t i = 0u; i < MUTE_SLOTS; i++) {
            tbl[i].addr = g_mute_addr[i];
            sfx_table_clean(i);
        }
        g_muted = 0u;
    }
}

uint32_t feat_sfx_custom_count(void)
{
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < SOUND_SLOT_COUNT; i++) {
        if (slot_is_custom(i))
            n++;
    }
    return n;
}

/* Returns 1 if [cand_start, cand_end) conflicts with any registered Luminol
 * region, any other live sound-table slot, or any LMXTSLOT header for a
 * different index. */
static int range_conflicts(uint32_t idx, uint32_t cand_start, uint32_t cand_end, int menu_bg_active)
{
    if (cand_start < SCRATCH_PHYS_START || cand_end > SCRATCH_PHYS_END || cand_end <= cand_start)
        return 1;

    /* (0) Every registered Luminol region is busy unconditionally: LUT work/snap,
     *     stack, diag and wallpaper. This must run before the slot checks. */
    if (lmn_region_overlaps(cand_start, cand_end))
        return 1;
    (void)menu_bg_active; /* wallpaper reservation is unconditional in the registry */

    const volatile s5_sound_entry_t *tbl = (const volatile s5_sound_entry_t *)SOUND_TABLE_VA;
    for (uint32_t i = 0u; i < SOUND_SLOT_COUNT; i++) {
        if (i == idx)
            continue;
        uint32_t pcm = (tbl[i].addr & 0x7FFFFFFFu) | 0x80000000u;
        uint32_t sz  = tbl[i].size;
        if (pcm >= SCRATCH_PHYS_START && pcm < SCRATCH_PHYS_END && sz > 0u) {
            uint32_t st = (pcm >= SCRATCH_PHYS_START + LMXT_HDR_SIZE) ? (pcm - LMXT_HDR_SIZE) : SCRATCH_PHYS_START;
            st &= ~(SCRATCH_BLOCK_SIZE - 1u);
            uint32_t en = round_up_1k(pcm + sz + LMXT_TAIL_BYTES);
            if (cand_start < en && st < cand_end)
                return 1;
        }
    }

    for (uint32_t a = cand_start; a < cand_end; a += SCRATCH_BLOCK_SIZE) {
        const volatile uint32_t *h = (const volatile uint32_t *)a;
        if (h[0] == LMXT_MAGIC_LO && h[1] == LMXT_MAGIC_HI &&
            h[2] < SOUND_SLOT_COUNT && h[2] != idx &&
            h[3] > 0u && h[3] <= SFX_MAX_SAMPLES) {
            return 1;
        }
    }
    return 0;
}

static uint32_t alloc_sfx_region(uint32_t idx, uint32_t samples, int menu_bg_active)
{
    uint32_t need = round_up_1k(LMXT_HDR_SIZE + samples * 2u + LMXT_TAIL_BYTES);

    /* 1. Try to reuse this slot's existing scratch region if valid and big enough */
    const volatile s5_sound_entry_t *tbl = (const volatile s5_sound_entry_t *)SOUND_TABLE_VA;
    uint32_t cur_pcm = (tbl[idx].addr & 0x7FFFFFFFu) | 0x80000000u;
    if (cur_pcm >= SCRATCH_PHYS_START + LMXT_HDR_SIZE && cur_pcm < SCRATCH_PHYS_END) {
        uint32_t cur_start = cur_pcm - LMXT_HDR_SIZE;
        if ((cur_start % SCRATCH_BLOCK_SIZE) == 0u &&
            !range_conflicts(idx, cur_start, cur_start + need, menu_bg_active)) {
            return cur_start;
        }
    }

    /* 2. First-fit 1 KiB-aligned scan.  Start above the Luminol stack region
     * [0x8F1F0000,0x8F200000): a 3 s 44.1 kHz slot (126,976 B PCM + 2 KiB
     * tail) otherwise ends at 0x8F1F0810 and overlaps the live stack by
     * 0x810 bytes, corrupting stack frames depending on call depth.  Wrap
     * around to the low pool only if the upper window is full. */
    for (uint32_t a = LMN_STACK_PHYS_END; a + need <= SCRATCH_PHYS_END; a += SCRATCH_BLOCK_SIZE) {
        if (!range_conflicts(idx, a, a + need, menu_bg_active))
            return a;
    }
    for (uint32_t a = SCRATCH_PHYS_START; a + need <= LMN_STACK_PHYS_START; a += SCRATCH_BLOCK_SIZE) {
        if (!range_conflicts(idx, a, a + need, menu_bg_active))
            return a;
    }
    return 0u;
}

typedef struct {
    uint16_t channels;
    uint32_t sample_rate;
    uint16_t bits;
    uint32_t data_off;
    uint32_t data_bytes;
} wav_info_t;

static int parse_wav_header(const uint8_t *buf, uint32_t len, wav_info_t *info)
{
    mem_zero(info, sizeof(*info));
    if (len < 44u)
        return -1;
    if (rd_u32le(buf + 0) != 0x46464952u || /* "RIFF" */
        rd_u32le(buf + 8) != 0x45564157u)   /* "WAVE" */
        return -2;

    uint32_t pos = 12u;
    int got_fmt = 0, got_data = 0;
    while (pos + 8u <= len) {
        uint32_t cid = rd_u32le(buf + pos);
        uint32_t csz = rd_u32le(buf + pos + 4u);
        uint32_t body = pos + 8u;
        if (cid == 0x20746D66u && csz >= 16u && body + 16u <= len) { /* "fmt " */
            uint16_t afmt = rd_u16le(buf + body + 0u);
            info->channels    = rd_u16le(buf + body + 2u);
            info->sample_rate = rd_u32le(buf + body + 4u);
            info->bits        = rd_u16le(buf + body + 14u);
            if (afmt != 1u || info->bits != 16u ||
                (info->channels != 1u && info->channels != 2u) ||
                info->sample_rate < 8000u || info->sample_rate > 96000u) {
                return -3;
            }
            got_fmt = 1;
        } else if (cid == 0x61746164u) { /* "data" */
            info->data_off = body;
            info->data_bytes = csz;
            got_data = 1;
            break;
        }
        uint32_t step = 8u + ((csz + 1u) & ~1u);
        if (step < 8u || pos + step <= pos)
            break;
        pos += step;
    }
    return (got_fmt && got_data && info->data_bytes >= 2u) ? 0 : -4;
}

static uint32_t mul_div_u32(uint32_t a, uint32_t b, uint32_t d)
{
    if (d == 0u)
        return 0u;
    uint64_t num = (uint64_t)a * (uint64_t)b;
    uint32_t q = 0u;
    uint64_t rem = 0u;
    for (int i = 63; i >= 0; i--) {
        rem = (rem << 1) | ((num >> i) & 1u);
        if (rem >= d) {
            rem -= d;
            if (i < 32)
                q |= (1u << i);
        }
    }
    return q;
}

static int16_t read_mono_sample(const uint8_t *pcm, uint32_t frame_idx, uint16_t ch)
{
    if (ch == 1u) {
        return (int16_t)rd_u16le(pcm + frame_idx * 2u);
    }
    int32_t l = (int16_t)rd_u16le(pcm + frame_idx * 4u);
    int32_t r = (int16_t)rd_u16le(pcm + frame_idx * 4u + 2u);
    return (int16_t)((l + r) >> 1);
}

int feat_sfx_apply_wav_mem(const luminol_ctx_t *ctx, uint32_t idx,
                           const uint8_t *wav_data, uint32_t wav_len,
                           int menu_bg_active)
{
    feat_sfx_init();
    if (idx >= SOUND_SLOT_COUNT || !wav_data || wav_len < 44u)
        return -1;

    wav_info_t wi;
    if (parse_wav_header(wav_data, wav_len, &wi) != 0)
        return -2;
    if (wi.data_off >= wav_len)
        return -3;
    uint32_t avail = wav_len - wi.data_off;
    if (wi.data_bytes > avail)
        wi.data_bytes = avail;

    uint32_t frame_bytes = (uint32_t)wi.channels * 2u;
    uint32_t in_frames = wi.data_bytes / frame_bytes;
    if (in_frames == 0u)
        return -4;

    uint32_t out_samples = mul_div_u32(in_frames, SFX_TARGET_RATE, wi.sample_rate);
    if (out_samples == 0u)
        out_samples = 1u;
    if (out_samples > SFX_MAX_SAMPLES)
        out_samples = SFX_MAX_SAMPLES;

    uint32_t region = alloc_sfx_region(idx, out_samples, menu_bg_active);
    if (region == 0u)
        return -5; /* Insufficient contiguous scratch RAM */

    /* Write 16-byte LMXTSLOT header */
    volatile uint32_t *hdr = (volatile uint32_t *)region;
    hdr[0] = LMXT_MAGIC_LO;
    hdr[1] = LMXT_MAGIC_HI;
    hdr[2] = idx;
    hdr[3] = out_samples;

    /* Convert / resample into PCM destination */
    volatile int16_t *dst = (volatile int16_t *)(region + LMXT_HDR_SIZE);
    const uint8_t *src = wav_data + wi.data_off;
    if (wi.sample_rate == SFX_TARGET_RATE) {
        for (uint32_t i = 0u; i < out_samples; i++)
            dst[i] = read_mono_sample(src, i, wi.channels);
    } else {
        /* 16.16 fixed-point linear interpolation */
        uint32_t step_fp = mul_div_u32(wi.sample_rate, 65536u, SFX_TARGET_RATE);
        uint32_t pos_fp = 0u;
        for (uint32_t i = 0u; i < out_samples; i++) {
            uint32_t f0 = pos_fp >> 16;
            uint32_t frac = pos_fp & 0xFFFFu;
            if (f0 >= in_frames) f0 = in_frames - 1u;
            uint32_t f1 = (f0 + 1u < in_frames) ? (f0 + 1u) : f0;
            int32_t s0 = read_mono_sample(src, f0, wi.channels);
            int32_t s1 = read_mono_sample(src, f1, wi.channels);
            dst[i] = (int16_t)(s0 + (((s1 - s0) * (int32_t)frac) >> 16));
            pos_fp += step_fp;
        }
    }

    /* Append 2,048-byte zero silent DMA overrun tail */
    volatile uint8_t *tail = (volatile uint8_t *)(region + LMXT_HDR_SIZE + out_samples * 2u);
    for (uint32_t i = 0u; i < LMXT_TAIL_BYTES; i++)
        tail[i] = 0u;

    uint32_t total_span = round_up_1k(LMXT_HDR_SIZE + out_samples * 2u + LMXT_TAIL_BYTES);
    if (ctx && ctx->cache_flush)
        ctx->cache_flush((const void *)region, total_span);
    __asm volatile("dsb sy" ::: "memory");

    /* Retarget official 32-byte sound table entry (bit31 cleared virtual address) */
    volatile s5_sound_entry_t *tbl = (volatile s5_sound_entry_t *)SOUND_TABLE_VA;
    uint32_t pcm_virt = (region + LMXT_HDR_SIZE) & 0x7FFFFFFFu;
    tbl[idx].addr = pcm_virt;
    tbl[idx].size = out_samples * 2u;
    if (ctx && ctx->cache_flush)
        ctx->cache_flush((const void *)&tbl[idx], sizeof(s5_sound_entry_t));
    __asm volatile("dsb sy" ::: "memory");
    return 0;
}

/* Stream-parse a WAV file from SD directly into allocated scratch RAM (no large temp buffer!) */
static int apply_wav_file(const luminol_ctx_t *ctx, s5_file_t *f, uint32_t idx, int menu_bg_active)
{
    uint32_t n0 = ctx->file_read(f, g_wav_chunk, sizeof(g_wav_chunk));
    if (n0 >= 0x80000000u || n0 < 44u)
        return -2;

    wav_info_t wi;
    if (parse_wav_header(g_wav_chunk, n0, &wi) != 0)
        return -3;

    uint32_t frame_bytes = (uint32_t)wi.channels * 2u;
    uint32_t in_frames = wi.data_bytes / frame_bytes;
    if (in_frames == 0u)
        return -4;

    uint32_t out_samples = mul_div_u32(in_frames, SFX_TARGET_RATE, wi.sample_rate);
    if (out_samples == 0u) out_samples = 1u;
    if (out_samples > SFX_MAX_SAMPLES) out_samples = SFX_MAX_SAMPLES;

    uint32_t region = alloc_sfx_region(idx, out_samples, menu_bg_active);
    if (region == 0u)
        return -5;

    /* Seek to exact PCM data start */
    if (ctx->file_seek)
        ctx->file_seek(f, (int64_t)wi.data_off, 0);

    volatile uint32_t *hdr = (volatile uint32_t *)region;
    hdr[0] = LMXT_MAGIC_LO;
    hdr[1] = LMXT_MAGIC_HI;
    hdr[2] = idx;
    hdr[3] = out_samples;

    volatile int16_t *dst = (volatile int16_t *)(region + LMXT_HDR_SIZE);
    uint32_t written = 0u;
    uint32_t step_fp = mul_div_u32(wi.sample_rate, 65536u, SFX_TARGET_RATE);
    uint32_t acc_fp = 0u;
    uint32_t cur_in_frame = 0u;
    uint32_t buf_frames = 0u;
    uint32_t buf_base_frame = 0u;
    int16_t  last_s = 0;

    while (written < out_samples) {
        uint32_t want_frame = acc_fp >> 16;
        while (want_frame >= buf_base_frame + buf_frames) {
            uint32_t chunk_max = (sizeof(g_wav_chunk) / frame_bytes) * frame_bytes;
            uint32_t nr = ctx->file_read(f, g_wav_chunk, chunk_max);
            if (nr >= 0x80000000u || nr < frame_bytes) {
                /* EOF early: pad remaining with silence */
                while (written < out_samples)
                    dst[written++] = 0;
                goto done_pcm;
            }
            buf_base_frame = cur_in_frame;
            buf_frames = nr / frame_bytes;
            cur_in_frame += buf_frames;
        }
        uint32_t rel = want_frame - buf_base_frame;
        int16_t s0 = read_mono_sample(g_wav_chunk, rel, wi.channels);
        if (wi.sample_rate == SFX_TARGET_RATE) {
            dst[written++] = s0;
            acc_fp += 0x10000u;
        } else {
            int16_t s1 = (rel + 1u < buf_frames) ? read_mono_sample(g_wav_chunk, rel + 1u, wi.channels) : s0;
            uint32_t frac = acc_fp & 0xFFFFu;
            dst[written++] = (int16_t)(s0 + (((int32_t)(s1 - s0) * (int32_t)frac) >> 16));
            acc_fp += step_fp;
        }
        last_s = s0;
    }
    (void)last_s;

done_pcm:
    {
        volatile uint8_t *tail = (volatile uint8_t *)(region + LMXT_HDR_SIZE + out_samples * 2u);
        for (uint32_t i = 0u; i < LMXT_TAIL_BYTES; i++)
            tail[i] = 0u;
    }
    uint32_t total_span = round_up_1k(LMXT_HDR_SIZE + out_samples * 2u + LMXT_TAIL_BYTES);
    if (ctx->cache_flush)
        ctx->cache_flush((const void *)region, total_span);
    __asm volatile("dsb sy" ::: "memory");

    volatile s5_sound_entry_t *tbl = (volatile s5_sound_entry_t *)SOUND_TABLE_VA;
    tbl[idx].addr = (region + LMXT_HDR_SIZE) & 0x7FFFFFFFu;
    tbl[idx].size = out_samples * 2u;
    if (ctx->cache_flush)
        ctx->cache_flush((const void *)&tbl[idx], sizeof(s5_sound_entry_t));
    __asm volatile("dsb sy" ::: "memory");
    return 0;
}

int feat_sfx_apply_slot_sd(const luminol_ctx_t *ctx, uint32_t idx, int menu_bg_active)
{
    feat_sfx_init();
    if (idx >= SOUND_SLOT_COUNT)
        return -1;

    /* Optional QEMU-only in-RAM test staging fallback (never active on real HW) */
    if (ctx && (ctx->drive == 0xFFu || ctx->drive == 0xFFFFu)) {
        const volatile uint32_t *qs = (const volatile uint32_t *)0x8F300080u;
        if (qs[0] == 0x554D4551u && qs[1] != 0u && qs[2] >= 44u) {
            return feat_sfx_apply_wav_mem(ctx, idx, (const uint8_t *)qs[1], qs[2], menu_bg_active);
        }
    }

    if (!ctx || !ctx->file_open || !ctx->file_read || !ctx->file_close)
        return -1;

    /* Try slot-specific LUMINOL\SFX\XX.WAV first, then fallback LUMINOL\SFX\CUSTOM.WAV */
    char rel[32] = "LUMINOL\\SFX\\00.WAV";
    rel[12] = (char)('0' + (idx / 10u));
    rel[13] = (char)('0' + (idx % 10u));

    s5_file_t f;
    int opened = ui_sd_open(ctx, &f, rel, 0);
    if (opened < 0)
        opened = ui_sd_open(ctx, &f, "LUMINOL\\SFX\\CUSTOM.WAV", 0);
    if (opened < 0)
        return -10; /* File not found on SD */

    int rc = apply_wav_file(ctx, &f, idx, menu_bg_active);
    ctx->file_close(&f);
    return rc;
}

int feat_sfx_apply_boot(const luminol_ctx_t *ctx, const luminol_cfg_t *cfg)
{
    feat_sfx_init();
    if (!cfg || !cfg->sfx_enable || cfg->sfx_slot_mask == 0u)
        return 0;
    int ok = 0;
    for (uint32_t i = 0u; i < SOUND_SLOT_COUNT; i++) {
        if (cfg->sfx_slot_mask & (1u << i)) {
            if (feat_sfx_apply_slot_sd(ctx, i, cfg->menu_bg_enable != 0u) == 0)
                ok++;
        }
    }
    return ok;
}

int feat_sfx_restore_slot(const luminol_ctx_t *ctx, uint32_t idx)
{
    feat_sfx_init();
    if (idx >= SOUND_SLOT_COUNT)
        return -1;
    volatile s5_sound_entry_t *tbl = (volatile s5_sound_entry_t *)SOUND_TABLE_VA;
    tbl[idx].addr  = g_stock_tbl[idx].addr;
    tbl[idx].addr2 = g_stock_tbl[idx].addr2;
    tbl[idx].size  = g_stock_tbl[idx].size;
    if (ctx && ctx->cache_flush)
        ctx->cache_flush((const void *)&tbl[idx], sizeof(s5_sound_entry_t));
    __asm volatile("dsb sy" ::: "memory");
    return 0;
}

void feat_sfx_restore_all(const luminol_ctx_t *ctx)
{
    for (uint32_t i = 0u; i < SOUND_SLOT_COUNT; i++)
        feat_sfx_restore_slot(ctx, i);
}

void feat_sfx_preview(uint32_t idx)
{
    if (idx >= SOUND_SLOT_COUNT)
        return;
    sound_play_fn play = (sound_play_fn)FN_SOUND_PLAY_WRAP;
    play(idx, 0u);
}

/* ---- Interactive 28-Slot Sound Manager UI ------------------------------ */
#define SFX_VISIBLE_ROWS 6

static void render_sfx_ui(const luminol_cfg_t *cfg, int cursor, int scroll, const char *msg)
{
    /* cursor: 0 = Master Enable, 1 = Batch Apply Checked, 2 = Restore All,
     * 3..(3+27) = k_slot_order[cursor-3] */
    ui_draw_chrome(NULL, NULL, NULL);

    /* Top 3 control bar buttons (y=88..134) */
    for (int i = 0; i < 3; i++) {
        uint32_t bx = 32u + (uint32_t)i * 304u;
        uint32_t bg = (cursor == i) ? COL_ROW_SEL : COL_PANEL;
        ui_fill_rect(bx, 88u, 288u, 46u, bg);
        ui_draw_border(bx, 88u, 288u, 46u, (cursor == i) ? COL_ACCENT : COL_BORDER);
    }

    /* 6 visible sound slot rows (y=152 + r*68) */
    const volatile s5_sound_entry_t *tbl = (const volatile s5_sound_entry_t *)SOUND_TABLE_VA;
    for (int r = 0; r < SFX_VISIBLE_ROWS; r++) {
        int list_idx = scroll + r;
        if (list_idx >= (int)SOUND_SLOT_COUNT)
            break;
        uint32_t slot = k_slot_order[list_idx];
        uint32_t y = 152u + (uint32_t)r * 68u;
        int is_sel = (cursor == 3 + list_idx);
        ui_fill_rect(32u, y, 896u, 58u, is_sel ? COL_ROW_SEL : COL_PANEL);
        if (is_sel)
            ui_fill_rect(32u, y, 6u, 58u, COL_ACCENT);

        /* Checkbox */
        int checked = (cfg->sfx_slot_mask & (1u << slot)) != 0u;
        ui_fill_rect(50u, y + 16u, 26u, 26u, checked ? COL_ACCENT : COL_BG);
        ui_draw_border(50u, y + 16u, 26u, 26u, checked ? COL_ACCENT : COL_TXT_DIM);

        /* Live status badge */
        int is_cust = slot_is_custom(slot);
        ui_fill_rect(738u, y + 11u, 174u, 36u, is_cust ? COL_GREEN : COL_SLATE);
    }

    ui_fdl_frame_t fdl;
    if (ui_fdl_begin(&fdl)) {
        char line[96];
        char *p;
        ui_fdl_text(32, 20, 32, COL_ACCENT, "\xE6\x8F\x90\xE7\xA4\xBA\xE9\x9F\xB3\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89  Custom SFX (28)");
        p = str_append(line, line + sizeof(line), "Active: ");
        p = str_append_u32(p, line + sizeof(line), feat_sfx_custom_count());
        str_append(p, line + sizeof(line), "/28");
        ui_fdl_text(780, 26, 22, COL_TXT_HI, line);

        /* Top 3 control labels */
        ui_fdl_text(48, 100, 21, cfg->sfx_enable ? COL_GREEN : COL_TXT_DIM,
                    cfg->sfx_enable ? "\xE5\xBC\x80\xE6\x9C\xBA\xE8\x87\xAA\xE5\x8A\xA8\xE5\x8A\xA0\xE8\xBD\xBD: ON"
                                    : "\xE5\xBC\x80\xE6\x9C\xBA\xE8\x87\xAA\xE5\x8A\xA8\xE5\x8A\xA0\xE8\xBD\xBD: OFF");
        ui_fdl_text(352, 100, 21, (cursor == 1) ? COL_ACCENT : COL_TXT_HI,
                    "\xE5\xBA\x94\xE7\x94\xA8\xE5\xB7\xB2\xE5\x8B\xBE\xE9\x80\x89\xE9\xA1\xB9 (SD)");
        ui_fdl_text(656, 100, 21, (cursor == 2) ? COL_RED : COL_TXT_HI,
                    "\xE5\x85\xA8\xE9\x83\xA8\xE6\x81\xA2\xE5\xA4\x8D\xE5\x8E\x9F\xE5\x8E\x82");

        for (int r = 0; r < SFX_VISIBLE_ROWS; r++) {
            int list_idx = scroll + r;
            if (list_idx >= (int)SOUND_SLOT_COUNT)
                break;
            uint32_t slot = k_slot_order[list_idx];
            int32_t y = 152 + r * 68;
            int is_sel = (cursor == 3 + list_idx);
            int checked = (cfg->sfx_slot_mask & (1u << slot)) != 0u;
            if (checked)
                ui_fdl_text(55, y + 17, 20, COL_BG, "X");

            p = str_append(line, line + sizeof(line), "#");
            if (slot < 10u) p = str_append(p, line + sizeof(line), "0");
            p = str_append_u32(p, line + sizeof(line), slot);
            p = str_append(p, line + sizeof(line), "  ");
            str_append(p, line + sizeof(line), k_slot_names[slot]);
            ui_fdl_text(92, y + 16, 23, is_sel ? COL_TXT_HI : COL_TXT_DIM, line);

            int is_cust = slot_is_custom(slot);
            uint32_t ms = (tbl[slot].size * 1000u) / (SFX_TARGET_RATE * 2u);
            p = str_append(line, line + sizeof(line), is_cust ? "CUSTOM " : "STOCK ");
            p = str_append_u32(p, line + sizeof(line), ms);
            str_append(p, line + sizeof(line), "ms");
            ui_fdl_text(748, y + 18, 19, COL_BG, line);
        }

        if (msg && msg[0]) {
            ui_fdl_text(32, (int32_t)LCD_H - 38, 21, COL_ACCENT, msg);
        } else {
            ui_fdl_text(32, (int32_t)LCD_H - 38, 19, COL_TXT_DIM,
                        "UP/DN:Move  L/R:Check/Play  SET:Apply XX.WAV/CUSTOM.WAV  BACK:Exit");
        }
    }
    ui_fdl_end_sync(&fdl, COL_PANEL);
}

int feat_sfx_ui(const luminol_ctx_t *ctx, luminol_cfg_t *cfg)
{
    feat_sfx_init();
    int cursor = 3; /* Start directly on #1 Focus Beep! */
    int scroll = 0;
    int changed = 0;
    const char *msg = "Put WAV in LUMINOL\\SFX\\01.WAV..27.WAV or CUSTOM.WAV";

    ui_wait_release(BTN_SET | BTN_RIGHT);
    uint32_t prev = ui_poll_buttons();
    render_sfx_ui(cfg, cursor, scroll, msg);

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
            if (cursor > 0) cursor--;
            if (cursor >= 3 && (cursor - 3) < scroll)
                scroll = cursor - 3;
        } else if (edge & BTN_DOWN) {
            if (cursor < 3 + (int)SOUND_SLOT_COUNT - 1) cursor++;
            if (cursor >= 3 && (cursor - 3) >= scroll + SFX_VISIBLE_ROWS)
                scroll = (cursor - 3) - SFX_VISIBLE_ROWS + 1;
        } else if (cursor < 3) {
            if (edge & BTN_LEFT) {
                cursor = (cursor + 2) % 3;
            } else if (edge & BTN_RIGHT) {
                cursor = (cursor + 1) % 3;
            } else if (edge & BTN_SET) {
                if (cursor == 0) {
                    cfg->sfx_enable ^= 1u;
                    changed = 1;
                    msg = cfg->sfx_enable ? "Auto-load SFX at boot: ON" : "Auto-load SFX at boot: OFF";
                } else if (cursor == 1) {
                    int applied = 0, failed = 0;
                    for (uint32_t i = 0u; i < SOUND_SLOT_COUNT; i++) {
                        if (cfg->sfx_slot_mask & (1u << i)) {
                            if (feat_sfx_apply_slot_sd(ctx, i, cfg->menu_bg_enable != 0u) == 0)
                                applied++;
                            else
                                failed++;
                        }
                    }
                    if (applied > 0) {
                        cfg->sfx_enable = 1u;
                        changed = 1;
                    }
                    msg = (applied > 0 && failed == 0) ? "Applied all checked WAV slots from SD!"
                        : (applied > 0) ? "Partially applied (some WAV files missing/invalid)."
                        : "No WAV applied (check slots & LUMINOL\\SFX\\*.WAV).";
                } else if (cursor == 2) {
                    feat_sfx_restore_all(ctx);
                    cfg->sfx_slot_mask = 0u;
                    cfg->sfx_enable = 0u;
                    changed = 1;
                    msg = "All 28 sound slots restored to stock firmware defaults.";
                }
            }
        } else {
            uint32_t slot = k_slot_order[cursor - 3];
            if (edge & BTN_LEFT) {
                cfg->sfx_slot_mask ^= (1u << slot);
                changed = 1;
                msg = (cfg->sfx_slot_mask & (1u << slot)) ? "Slot checked for batch/boot load."
                                                          : "Slot unchecked.";
            } else if (edge & BTN_RIGHT) {
                feat_sfx_preview(slot);
                msg = "Previewing slot sound...";
            } else if (edge & BTN_SET) {
                if (slot_is_custom(slot)) {
                    feat_sfx_restore_slot(ctx, slot);
                    cfg->sfx_slot_mask &= ~(1u << slot);
                    changed = 1;
                    msg = "Restored slot to stock sound.";
                } else {
                    int rc = feat_sfx_apply_slot_sd(ctx, slot, cfg->menu_bg_enable != 0u);
                    if (rc == 0) {
                        cfg->sfx_slot_mask |= (1u << slot);
                        cfg->sfx_enable = 1u;
                        changed = 1;
                        msg = "Custom WAV loaded & applied immediately!";
                    } else if (rc == -10) {
                        msg = "WAV not found (need LUMINOL\\SFX\\XX.WAV or CUSTOM.WAV).";
                    } else if (rc == -5) {
                        msg = "Insufficient scratch RAM (check Memory Diagnostics).";
                    } else {
                        msg = "Invalid WAV (require 16-bit PCM mono/stereo, 8-96kHz).";
                    }
                }
            }
        }
        render_sfx_ui(cfg, cursor, scroll, msg);
    }
    ui_wait_release(BTN_BACK | BTN_SET);
    return changed;
}

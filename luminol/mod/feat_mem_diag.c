/* feat_mem_diag.c — Read-only 8 MiB scratch RAM scanner & visual diagnostics UI.
 *
 * Scans [0x8F000000, 0x8F800000) (8,192 x 1 KiB blocks), compatible with
 * playground/Lumix_Tool/app/memory.mjs while strictly recognizing every region
 * registered in the shared scratch reservation registry (ui_gfx.c).
 */
#include <stddef.h>
#include "feat_mem_diag.h"
#include "ui_gfx.h"

/* LMXTSLOT 16-byte header matching Lumix_Tool s5focus.py */
#define LMXT_MAGIC_LO   0x54584D4Cu /* "LMXT" */
#define LMXT_MAGIC_HI   0x544F4C53u /* "SLOT" */
#define LMXT_TAIL_BYTES 2048u
#define LMXT_MAX_SAMPLES (3u * 44100u)

/* Raw scan classes (2-bit map stores MEM_KIND_*). */
#define RAW_FREE55      0u
#define RAW_ZERO        1u
#define RAW_DATA        2u
#define RAW_SFX         3u

/* Packed 2-bit classification map: 8,192 blocks x 2 bits = 2,048 B.
 * Kept strictly stack-local: neither .bss nor the 8 MiB pool is touched by
 * the scan. The map is scratch only; the summary/runs in `out` are the
 * persistent result. */

static inline void kind_set(uint8_t *map, uint32_t b, uint8_t k)
{
    uint32_t sh = (b & 3u) * 2u;
    map[b >> 2] = (uint8_t)((map[b >> 2] & ~(3u << sh)) |
                            ((uint32_t)(k & 3u) << sh));
}

static inline uint8_t kind_get(const uint8_t *map, uint32_t b)
{
    return (uint8_t)((map[b >> 2] >> ((b & 3u) * 2u)) & 3u);
}

int feat_mem_is_reserved(uint32_t phys_start, uint32_t phys_end, int menu_bg_active)
{
    (void)menu_bg_active; /* wallpaper is registered; kept for API compatibility */
    return lmn_region_overlaps(phys_start, phys_end);
}

static int is_lmxt_header(const volatile uint32_t *p)
{
    if (p[0] != LMXT_MAGIC_LO || p[1] != LMXT_MAGIC_HI)
        return 0;
    uint32_t idx = p[2];
    uint32_t samples = p[3];
    return (idx < SOUND_SLOT_COUNT && samples > 0u && samples <= LMXT_MAX_SAMPLES);
}

static uint8_t classify_1k(uint32_t phys_addr)
{
    const volatile uint32_t *p = (const volatile uint32_t *)phys_addr;
    if (is_lmxt_header(p))
        return RAW_SFX;
    uint32_t first = p[0];
    if (first == 0x55555555u || first == 0x00000000u) {
        for (uint32_t i = 1u; i < 256u; i++) {
            if (p[i] != first)
                return RAW_DATA;
        }
        return (first == 0x55555555u) ? RAW_FREE55 : RAW_ZERO;
    }
    return RAW_DATA;
}

static void mark_blocks(uint8_t *map, uint32_t phys_start, uint32_t phys_end, uint8_t kind)
{
    if (phys_end <= SCRATCH_PHYS_START || phys_start >= SCRATCH_PHYS_END)
        return;
    if (phys_start < SCRATCH_PHYS_START)
        phys_start = SCRATCH_PHYS_START;
    if (phys_end > SCRATCH_PHYS_END)
        phys_end = SCRATCH_PHYS_END;
    uint32_t b0 = (phys_start - SCRATCH_PHYS_START) / SCRATCH_BLOCK_SIZE;
    uint32_t b1 = (phys_end - SCRATCH_PHYS_START + SCRATCH_BLOCK_SIZE - 1u) / SCRATCH_BLOCK_SIZE;
    if (b1 > SCRATCH_TOTAL_BLOCKS)
        b1 = SCRATCH_TOTAL_BLOCKS;
    for (uint32_t b = b0; b < b1; b++)
        kind_set(map, b, kind);
}

void feat_mem_diag_scan(mem_diag_summary_t *out, int menu_bg_active)
{
    (void)menu_bg_active; /* every reserved region is registered unconditionally */
    uint8_t blk_kind[MEM_KIND_MAP_BYTES];
    mem_zero(out, sizeof(*out));
    out->total_kib = SCRATCH_TOTAL_BLOCKS;

    /* 0. Resolve live sound-table PCM ranges BEFORE scanning. A live slot may
     *    be the audio DMA target; reading it while the audio task is active can
     *    disturb the official stream. Classify those blocks as SFX without
     *    touching their contents, and reuse the ranges for the overlay below. */
    const volatile s5_sound_entry_t *tbl =
        (const volatile s5_sound_entry_t *)SOUND_TABLE_VA;
    struct { uint32_t start, end; } sfx_live[SOUND_SLOT_COUNT];
    uint32_t sfx_live_count = 0u;
    for (uint32_t i = 0u; i < SOUND_SLOT_COUNT; i++) {
        uint32_t pcm = (tbl[i].addr & 0x7FFFFFFFu) | 0x80000000u;
        uint32_t sz  = tbl[i].size;
        if (pcm >= SCRATCH_PHYS_START && pcm < SCRATCH_PHYS_END &&
            sz > 0u && sz <= 0x100000u) {
            uint32_t st = (pcm >= SCRATCH_PHYS_START + 16u) ? (pcm - 16u)
                                                             : SCRATCH_PHYS_START;
            uint32_t en = pcm + sz + LMXT_TAIL_BYTES;
            if (en > SCRATCH_PHYS_END)
                en = SCRATCH_PHYS_END;
            if (st < en) {
                sfx_live[sfx_live_count].start = st;
                sfx_live[sfx_live_count].end   = en;
                sfx_live_count++;
            }
        }
    }

    /* 1. Raw read-only 1 KiB classification across 8 MiB. 0x55-fill and
     *    all-zero both map to FREE; their split is kept for statistics.
     *    Live SFX/DMA blocks are skipped so this stays a pure metadata scan. */
    for (uint32_t b = 0u; b < SCRATCH_TOTAL_BLOCKS; b++) {
        /* Yield every 256 KiB so the live audio/UI tasks are not starved by the
         * full 8 MiB scan (the second scan runs while a custom SFX slot is live). */
        if ((b & 255u) == 0u)
            ui_sleep_ticks(1u);
        uint32_t addr = SCRATCH_PHYS_START + b * SCRATCH_BLOCK_SIZE;
        uint32_t block_end = addr + SCRATCH_BLOCK_SIZE;
        uint32_t j;
        for (j = 0u; j < sfx_live_count; j++) {
            if (addr < sfx_live[j].end && sfx_live[j].start < block_end)
                break;
        }
        if (j < sfx_live_count) {
            kind_set(blk_kind, b, MEM_KIND_SFX);
            continue;
        }
        uint8_t raw = classify_1k(addr);
        if (raw == RAW_FREE55) {
            out->free55_kib++;
            kind_set(blk_kind, b, MEM_KIND_FREE);
        } else if (raw == RAW_ZERO) {
            out->zero_kib++;
            kind_set(blk_kind, b, MEM_KIND_FREE);
        } else if (raw == RAW_SFX) {
            kind_set(blk_kind, b, MEM_KIND_SFX);
        } else {
            kind_set(blk_kind, b, MEM_KIND_DATA);
        }
    }

    /* 2. Overlay live sound-table allocations (already resolved above) */
    for (uint32_t i = 0u; i < sfx_live_count; i++)
        mark_blocks(blk_kind, sfx_live[i].start, sfx_live[i].end, MEM_KIND_SFX);
    out->sfx_live_count = sfx_live_count;

    /* 3. Overlay every registered Luminol-reserved region */
    uint32_t nreg = 0u;
    const lmn_region_t *reg = lmn_regions(&nreg);
    for (uint32_t i = 0u; i < nreg; i++)
        mark_blocks(blk_kind, reg[i].start, reg[i].end, MEM_KIND_LMN_SYS);

    /* 4. Aggregate stats, largest contiguous writable span, and merged runs */
    uint32_t cur_free = 0u;
    uint32_t run_start_b = 0u;
    uint8_t  run_kind = kind_get(blk_kind, 0);

    for (uint32_t b = 0u; b < SCRATCH_TOTAL_BLOCKS; b++) {
        uint8_t k = kind_get(blk_kind, b);
        if (k == MEM_KIND_DATA)        out->data_kib++;
        else if (k == MEM_KIND_SFX)    out->sfx_kib++;
        else if (k == MEM_KIND_LMN_SYS) out->lmn_sys_kib++;

        if (k == MEM_KIND_FREE || k == MEM_KIND_DATA) {
            out->writable_kib++;
            cur_free++;
            if (cur_free > out->largest_free_kib)
                out->largest_free_kib = cur_free;
        } else {
            cur_free = 0u;
        }

        if (b > 0u && k != run_kind) {
            if (out->run_count < MEM_MAX_RUNS) {
                mem_run_t *r = &out->runs[out->run_count++];
                r->start = SCRATCH_PHYS_START + run_start_b * SCRATCH_BLOCK_SIZE;
                r->end   = SCRATCH_PHYS_START + b * SCRATCH_BLOCK_SIZE;
                r->kib   = (uint16_t)(b - run_start_b);
                r->kind  = run_kind;
            }
            run_start_b = b;
            run_kind = k;
        }
    }
    if (out->run_count < MEM_MAX_RUNS) {
        mem_run_t *r = &out->runs[out->run_count++];
        r->start = SCRATCH_PHYS_START + run_start_b * SCRATCH_BLOCK_SIZE;
        r->end   = SCRATCH_PHYS_END;
        r->kib   = (uint16_t)(SCRATCH_TOTAL_BLOCKS - run_start_b);
        r->kind  = run_kind;
    }
}

static const char *kind_label(uint8_t k)
{
    switch (k) {
    case MEM_KIND_FREE:    return "Free";
    case MEM_KIND_DATA:    return "Data";
    case MEM_KIND_SFX:     return "SFX/Slot";
    case MEM_KIND_LMN_SYS: return "Luminol";
    default:               return "?";
    }
}

static uint32_t kind_color(uint8_t k)
{
    switch (k) {
    case MEM_KIND_FREE:    return COL_GREEN;
    case MEM_KIND_DATA:    return COL_SLATE;
    case MEM_KIND_SFX:     return COL_ACCENT;
    case MEM_KIND_LMN_SYS: return S5_RGB(0xA8, 0x55, 0xF7); /* Purple for Luminol reserved */
    default:               return COL_BORDER;
    }
}

int feat_mem_diag_export_sd(const luminol_ctx_t *ctx, const mem_diag_summary_t *sum)
{
    if (!ctx || !ctx->file_open || !ctx->file_write || !ctx->file_close)
        return -1;
    s5_file_t f;
    if (ui_sd_open(ctx, &f, "LUMINOL\\MEM_DIAG.TXT", 1) < 0)
        return -2;

    char buf[1024];
    char *p = buf;
    char *end = buf + sizeof(buf);
    p = str_append(p, end, "=== Luminol S5 Memory Diagnostics (0x8F000000..0x8F800000) ===\r\n");
    p = str_append(p, end, "Total KiB: "); p = str_append_u32(p, end, sum->total_kib);
    p = str_append(p, end, "  Writable: "); p = str_append_u32(p, end, sum->writable_kib);
    p = str_append(p, end, "  Largest: "); p = str_append_u32(p, end, sum->largest_free_kib);
    p = str_append(p, end, "\r\nFree55: "); p = str_append_u32(p, end, sum->free55_kib);
    p = str_append(p, end, "  Zero: "); p = str_append_u32(p, end, sum->zero_kib);
    p = str_append(p, end, "  Data: "); p = str_append_u32(p, end, sum->data_kib);
    p = str_append(p, end, "  SFX: "); p = str_append_u32(p, end, sum->sfx_kib);
    p = str_append(p, end, "  Luminol: "); p = str_append_u32(p, end, sum->lmn_sys_kib);
    p = str_append(p, end, "\r\n\r\nRuns:\r\n");
    ctx->file_write(&f, buf, (uint32_t)(p - buf));

    for (uint32_t i = 0u; i < sum->run_count; i++) {
        p = buf;
        p = str_append_hex8(p, end, sum->runs[i].start);
        p = str_append(p, end, " - ");
        p = str_append_hex8(p, end, sum->runs[i].end);
        p = str_append(p, end, "  ");
        p = str_append_u32(p, end, sum->runs[i].kib);
        p = str_append(p, end, " KiB  ");
        p = str_append(p, end, kind_label(sum->runs[i].kind));
        p = str_append(p, end, "\r\n");
        ctx->file_write(&f, buf, (uint32_t)(p - buf));
    }

    ctx->file_close(&f);
    return 0;
}

static void render_mem_diag(const mem_diag_summary_t *sum, int tab, int scroll,
                            const char *status_msg, int menu_bg_active)
{
    ui_draw_chrome(NULL, NULL, NULL);

    /* Top KPI stat cards (4 boxes across x=32..928, y=92..166) */
    for (int i = 0; i < 4; i++) {
        uint32_t x = 32u + (uint32_t)i * 226u;
        ui_fill_rect(x, 92u, 214u, 72u, COL_PANEL);
        ui_draw_border(x, 92u, 214u, 72u, COL_BORDER);
    }

    /* Visual 8 MiB segmented memory map bar (x=32..928, y=184..258) */
    ui_fill_rect(32u, 180u, 896u, 108u, COL_PANEL);
    ui_draw_border(32u, 180u, 896u, 108u, COL_BORDER);

    const uint32_t bar_x = 48u;
    const uint32_t bar_y = 212u;
    const uint32_t bar_w = 864u;
    const uint32_t bar_h = 34u;
    ui_fill_rect(bar_x, bar_y, bar_w, bar_h, COL_BG);

    for (uint32_t i = 0u; i < sum->run_count; i++) {
        uint32_t b0 = (sum->runs[i].start - SCRATCH_PHYS_START) / SCRATCH_BLOCK_SIZE;
        uint32_t b1 = (sum->runs[i].end - SCRATCH_PHYS_START) / SCRATCH_BLOCK_SIZE;
        uint32_t x0 = bar_x + (b0 * bar_w) / SCRATCH_TOTAL_BLOCKS;
        uint32_t x1 = bar_x + (b1 * bar_w) / SCRATCH_TOTAL_BLOCKS;
        if (x1 <= x0)
            x1 = x0 + 1u;
        if (x1 > bar_x + bar_w)
            x1 = bar_x + bar_w;
        ui_fill_rect(x0, bar_y, x1 - x0, bar_h, kind_color(sum->runs[i].kind));
    }
    ui_draw_border(bar_x, bar_y, bar_w, bar_h, COL_TXT_DIM);

    /* Legend color chips */
    static const uint8_t leg_kinds[4] = {
        MEM_KIND_FREE, MEM_KIND_DATA, MEM_KIND_SFX, MEM_KIND_LMN_SYS
    };
    for (int i = 0; i < 4; i++) {
        uint32_t lx = 48u + (uint32_t)i * 172u;
        ui_fill_rect(lx, 260u, 14u, 14u, kind_color(leg_kinds[i]));
    }

    /* Lower detail panel (y=302..568) with 2 tabs */
    ui_fill_rect(32u, 302u, 220u, 36u, (tab == 0) ? COL_ROW_SEL : COL_PANEL);
    ui_fill_rect(256u, 302u, 220u, 36u, (tab == 1) ? COL_ROW_SEL : COL_PANEL);
    if (tab == 0) ui_fill_rect(32u, 302u, 220u, 3u, COL_ACCENT);
    else          ui_fill_rect(256u, 302u, 220u, 3u, COL_ACCENT);

    ui_fill_rect(32u, 338u, 896u, 232u, COL_PANEL);
    ui_draw_border(32u, 338u, 896u, 232u, COL_BORDER);

    /* Render all text via FDL vector font */
    ui_fdl_frame_t fdl;
    if (ui_fdl_begin(&fdl)) {
        ui_fdl_text(32, 20, 32, COL_ACCENT, "\xE5\x86\x85\xE5\xAD\x98\xE8\xAF\x8A\xE6\x96\xAD  Memory Diagnostics");
        ui_fdl_text(740, 26, 22, COL_TXT_DIM, "8 MiB Scratch RO");

        /* KPI texts */
        char line[96];
        char *p;
        ui_fdl_text(44, 102, 18, COL_TXT_DIM, "\xE5\x8F\xAF\xE5\x86\x99\xE5\x85\xA5 / Writable");
        p = str_append_u32(line, line + sizeof(line), sum->writable_kib);
        str_append(p, line + sizeof(line), " KiB");
        ui_fdl_text(44, 128, 26, COL_GREEN, line);

        ui_fdl_text(270, 102, 18, COL_TXT_DIM, "\xE6\x9C\x80\xE5\xA4\xA7\xE8\xBF\x9E\xE7\xBB\xAD / Largest");
        p = str_append_u32(line, line + sizeof(line), sum->largest_free_kib);
        str_append(p, line + sizeof(line), " KiB");
        ui_fdl_text(270, 128, 26, COL_ACCENT, line);

        ui_fdl_text(496, 102, 18, COL_TXT_DIM, "\xE9\x9F\xB3\xE6\x95\x88\xE5\x8D\xA0\xE7\x94\xA8 / SFX Used");
        p = str_append_u32(line, line + sizeof(line), sum->sfx_kib);
        str_append(p, line + sizeof(line), " KiB");
        ui_fdl_text(496, 128, 26, COL_TXT_HI, line);

        ui_fdl_text(722, 102, 18, COL_TXT_DIM, "Luminol \xE7\xB3\xBB\xE7\xBB\x9F\xE4\xBF\x9D\xE7\x95\x99");
        p = str_append_u32(line, line + sizeof(line), sum->lmn_sys_kib);
        str_append(p, line + sizeof(line), " KiB");
        ui_fdl_text(722, 128, 26, S5_RGB(0xC0, 0x84, 0xFC), line);

        /* Bar header & scale */
        ui_fdl_text(48, 186, 18, COL_TXT_HI, "0x8F000000");
        ui_fdl_text(438, 186, 18, COL_TXT_DIM, "0x8F400000 (4 MiB)");
        ui_fdl_text(808, 186, 18, COL_TXT_HI, "0x8F800000");

        /* Legend labels (0x55 and zero are both FREE in the packed map).
         * The Free value is post-overlay so the four totals sum to 8,192K;
         * the raw 0x55/zero split remains available in MEM_DIAG.TXT. */
        static const char *const leg_names[4] = {
            "Free", "Data", "SFX/Slot", "Luminol"
        };
        const uint32_t leg_vals[4] = {
            sum->writable_kib - sum->data_kib, sum->data_kib, sum->sfx_kib, sum->lmn_sys_kib
        };
        for (int i = 0; i < 4; i++) {
            int32_t lx = 68 + i * 172;
            p = str_append(line, line + sizeof(line), leg_names[i]);
            p = str_append(p, line + sizeof(line), " ");
            p = str_append_u32(p, line + sizeof(line), leg_vals[i]);
            str_append(p, line + sizeof(line), "K");
            ui_fdl_text(lx, 257, 17, COL_TXT_DIM, line);
        }

        /* Lower tabs */
        ui_fdl_text(52, 310, 20, (tab == 0) ? COL_TXT_HI : COL_TXT_DIM, "\xE5\x85\xB3\xE9\x94\xAE\xE5\x8C\xBA\xE5\x9F\x9F & \xE9\x9F\xB3\xE6\x95\x88");
        ui_fdl_text(276, 310, 20, (tab == 1) ? COL_TXT_HI : COL_TXT_DIM, "\xE5\x8C\xBA\xE6\xAE\xB5\xE6\x98\x8E\xE7\xBB\x86 (Runs)");

        if (tab == 0) {
            ui_fdl_text(48, 352, 20, COL_ACCENT, "Luminol System Map:");
            ui_fdl_text(48, 382, 19, COL_TXT_HI, "Stub: 0x06351000 (1.4K)   WIN0: 0x06374000 (240K)   eep_ow: 0x062BA000 (OK)");
            p = str_append(line, line + sizeof(line), "LUT: 8F0C/8F0D (128K)  Stack: 8F1F (64K)  Diag: 8F30 (4K)  BG: 8F40 (");
            str_append(p, line + sizeof(line), menu_bg_active ? "2432K ON)" : "OFF)");
            ui_fdl_text(48, 412, 19, COL_TXT_DIM, line);

            ui_fdl_text(48, 448, 20, COL_ACCENT, "Live Custom Sound Allocations (0x06E35100 -> 0x8F):");
            const volatile s5_sound_entry_t *tbl = (const volatile s5_sound_entry_t *)SOUND_TABLE_VA;
            int shown = 0;
            for (uint32_t i = 0u; i < SOUND_SLOT_COUNT && shown < 3; i++) {
                uint32_t pcm = (tbl[i].addr & 0x7FFFFFFFu) | 0x80000000u;
                uint32_t sz  = tbl[i].size;
                if (pcm >= SCRATCH_PHYS_START && pcm < SCRATCH_PHYS_END && sz > 0u) {
                    p = str_append(line, line + sizeof(line), "Slot #");
                    p = str_append_u32(p, line + sizeof(line), i);
                    p = str_append(p, line + sizeof(line), " -> ");
                    p = str_append_hex8(p, line + sizeof(line), pcm);
                    p = str_append(p, line + sizeof(line), " (");
                    p = str_append_u32(p, line + sizeof(line), (sz + 1023u) / 1024u);
                    str_append(p, line + sizeof(line), " KiB PCM)");
                    ui_fdl_text(48, 478 + shown * 28, 19, COL_TXT_HI, line);
                    shown++;
                }
            }
            if (shown == 0) {
                ui_fdl_text(48, 480, 19, COL_TXT_DIM, "No custom sound slots currently allocated in 0x8F scratch RAM.");
            }
        } else {
            /* Scrollable merged runs list (6 rows visible) */
            p = str_append(line, line + sizeof(line), "Runs: ");
            p = str_append_u32(p, line + sizeof(line), sum->run_count);
            p = str_append(p, line + sizeof(line), "  (UP/DN scroll)");
            ui_fdl_text(48, 348, 19, COL_ACCENT, line);

            int max_rows = 6;
            for (int r = 0; r < max_rows; r++) {
                int idx = scroll + r;
                if (idx >= (int)sum->run_count)
                    break;
                const mem_run_t *run = &sum->runs[idx];
                p = str_append_hex8(line, line + sizeof(line), run->start);
                p = str_append(p, line + sizeof(line), " .. ");
                p = str_append_hex8(p, line + sizeof(line), run->end);
                p = str_append(p, line + sizeof(line), "   ");
                p = str_append_u32(p, line + sizeof(line), run->kib);
                p = str_append(p, line + sizeof(line), " KiB   ");
                str_append(p, line + sizeof(line), kind_label(run->kind));
                ui_fdl_text(48, 378 + r * 30, 20, kind_color(run->kind), line);
            }
        }

        if (status_msg && status_msg[0]) {
            ui_fdl_text(32, (int32_t)LCD_H - 38, 22, COL_ACCENT, status_msg);
        } else {
            ui_fdl_text(32, (int32_t)LCD_H - 38, 20, COL_TXT_DIM,
                        "L/R: Tab   UP/DN: Scroll   SET: Rescan & Export SD   BACK: Return");
        }
    }
    ui_fdl_end_sync(&fdl, COL_PANEL);
}

void feat_mem_diag_ui(const luminol_ctx_t *ctx, const luminol_cfg_t *cfg)
{
    mem_diag_summary_t sum;
    int bg_active = cfg ? (cfg->menu_bg_enable != 0u) : 0;
    int tab = 0;
    int scroll = 0;
    const char *msg = "Scan complete (read-only 8,192 KiB).";

    feat_mem_diag_scan(&sum, bg_active);
    ui_wait_release(BTN_SET | BTN_RIGHT);
    uint32_t prev = ui_poll_buttons();
    render_mem_diag(&sum, tab, scroll, msg, bg_active);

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
        } else if (edge & (BTN_LEFT | BTN_RIGHT)) {
            tab ^= 1;
            scroll = 0;
        } else if (edge & BTN_UP) {
            if (tab == 1 && scroll > 0)
                scroll--;
        } else if (edge & BTN_DOWN) {
            if (tab == 1 && scroll + 6 < (int)sum.run_count)
                scroll++;
        } else if (edge & BTN_SET) {
            feat_mem_diag_scan(&sum, bg_active);
            int rc = feat_mem_diag_export_sd(ctx, &sum);
            msg = (rc == 0) ? "Rescanned & exported to LUMINOL\\MEM_DIAG.TXT"
                            : "Rescanned OK (SD export skipped / no LUMINOL dir)";
        }
        render_mem_diag(&sum, tab, scroll, msg, bg_active);
    }
    ui_wait_release(BTN_BACK | BTN_SET);
}

/* feat_debug_report.c — Feature #4: diagnostics report page + \LUMINOL\REPORT.TXT.
 *
 * Two tabs, both read-only except the export button:
 *   Tab 0 "STATUS" : build identity, config, live feature state, telemetry.
 *   Tab 1 "SOUND TABLE" : per-slot allocation (custom vs stock) with the exact
 *                    VA/size the official audio DMA would consume.
 *
 * Design constraint (learned the hard way, see DEBUG_CARDS C12): never invent
 * state we cannot read.  Every value here comes from the config struct, the
 * diagnostic record, or a table the firmware itself consumes.
 */
#include <stddef.h>
#include "feat_debug_report.h"
#include "feat_lut.h"
#include "feat_menu_bg.h"
#include "feat_sfx.h"
#include "feat_spec_unlock.h"
#include "ui_gfx.h"

#define REPORT_MAX_LINES 20u
#define REPORT_LINE_LEN  112u

/* One shared text buffer: render and export never run concurrently, and a
 * second copy would cost 2.2 KiB of the scarce WIN0 .bss. */
static char g_lines[REPORT_MAX_LINES][REPORT_LINE_LEN];

/* Build identity is compiled in: bumping it is part of every release. */
static const char k_build[] = "2026-11-30 SD-only";

#define MT_ENTRY_VA 0x068A35A6u   /* official "Online Manual" entry we hook */
#define MT_STUB_VA  0x06351000u   /* resident stub, prog==ram */
#define EEP_PAGE_VA 0x062BA000u   /* eep_ow RAM shadow, page 208 */

static const char *persist_label(uint8_t pm)
{
    switch (pm) {
    case LUMINOL_PERSIST_SD_AUTO:  return "SD file only (0 NAND)";
    case LUMINOL_PERSIST_RAM_ONLY: return "RAM only";
    default:                       return "unknown";
    }
}

typedef struct {
    char *p;
    char *end;
} line_t;

static void ln_reset(line_t *l, char *buf)
{
    l->p = buf;
    l->end = buf + REPORT_LINE_LEN;
    buf[0] = '\0';
}

static void ln_str(line_t *l, const char *s) { l->p = str_append(l->p, l->end, s); }
static void ln_u32(line_t *l, uint32_t v)    { l->p = str_append_u32(l->p, l->end, v); }
static void ln_hex(line_t *l, uint32_t v)    { l->p = str_append_hex8(l->p, l->end, v); }

static void ln_kv_hex(line_t *l, const char *k, uint32_t v)
{
    ln_str(l, k);
    ln_hex(l, v);
}

static void ln_kv_u32(line_t *l, const char *k, uint32_t v)
{
    ln_str(l, k);
    ln_u32(l, v);
}

uint32_t feat_debug_report_build(const luminol_ctx_t *ctx,
                                 const luminol_cfg_t *cfg,
                                 char (*lines)[REPORT_LINE_LEN], uint32_t max_lines)
{
    uint32_t n = 0u;
    line_t l;

    if (n >= max_lines) return n;
    ln_reset(&l, lines[n++]);
    ln_str(&l, "=== Luminol report | build ");
    ln_str(&l, k_build);
    ln_str(&l, " ===");

    /* ---- identity ---- */
    if (n < max_lines) {
        ln_reset(&l, lines[n++]);
        ln_kv_hex(&l, "entry=", MT_ENTRY_VA);
        ln_str(&l, " stub=");
        ln_hex(&l, MT_STUB_VA);
        ln_kv_hex(&l, " eep=", EEP_PAGE_VA);
    }
    if (n < max_lines) {
        const volatile luminol_diag_t *d = ctx ? ctx->diag : NULL;
        ln_reset(&l, lines[n++]);
        ln_kv_hex(&l, "load=", d ? d->load_addr : 0u);
        ln_kv_u32(&l, " payload=", d ? d->payload_size : 0u);
        ln_str(&l, " drive=");
        if (!ctx) ln_str(&l, "?");
        else if (ctx->drive == 0xFFu) ln_str(&l, "mem(QEMU)");
        else if (ctx->drive == 1u) ln_str(&l, "b:");
        else ln_str(&l, "a:");
        ln_kv_u32(&l, " body=", ctx ? (uint32_t)ctx->body_ver : 0u);
    }

    /* ---- config ---- */
    if (n < max_lines) {
        ln_reset(&l, lines[n++]);
        ln_kv_u32(&l, "SAVES=", cfg ? cfg->save_count : 0u);
        ln_str(&l, " persist=");
        ln_str(&l, persist_label(cfg ? cfg->persist_mode : 0xFFu));
    }
    if (n < max_lines) {
        ln_reset(&l, lines[n++]);
        ln_str(&l, "mute=");
        ln_u32(&l, cfg ? cfg->focus_beep_mute : 0u);
        ln_str(&l, " bg=");
        ln_u32(&l, cfg ? cfg->menu_bg_enable : 0u);
        ln_str(&l, " op=");
        ln_u32(&l, cfg ? cfg->menu_bg_opacity : 0u);
        ln_str(&l, " mode=");
        ln_u32(&l, cfg ? cfg->menu_bg_mode : 0u);
        ln_str(&l, " sfx=");
        ln_u32(&l, cfg ? cfg->sfx_enable : 0u);
        ln_str(&l, " spec=");
        ln_u32(&l, cfg ? cfg->spec_unlock_enable : 0u);
    }

    /* ---- live feature state ---- */
    {
        lut_status_t lut;
        feat_lut_inspect(&lut);
        if (n < max_lines) {
            ln_reset(&l, lines[n++]);
            ln_str(&l, "LUT on=");
            ln_u32(&l, lut.enabled);
            ln_str(&l, " mode=");
            ln_u32(&l, lut.mode);
            ln_str(&l, " fix=");
            ln_u32(&l, lut.playback_fix);
            ln_str(&l, " slot=");
            ln_u32(&l, lut.va_id);
            ln_str(&l, " baked=");
            ln_u32(&l, lut.baked_count);
            ln_str(&l, " last=");
            ln_u32(&l, lut.last_w);
            ln_str(&l, "x");
            ln_u32(&l, lut.last_h);
        }
    }
    {
        spec_unlock_status_t sp;
        feat_spec_unlock_inspect(&sp);
        if (n < max_lines) {
            ln_reset(&l, lines[n++]);
            ln_str(&l, "SPEC anchors=");
            ln_u32(&l, sp.verified_anchors);
            ln_str(&l, "/");
            ln_u32(&l, sp.total_anchors);
            ln_str(&l, " unlocked=");
            ln_u32(&l, sp.unlocked);
            ln_str(&l, " patches=");
            ln_u32(&l, sp.unlocked_words);
            ln_str(&l, "/");
            ln_u32(&l, sp.total_patches);
            if (!sp.supported) {
                ln_str(&l, " fail=");
                ln_hex(&l, sp.fail_addr);
            }
        }
    }
    if (n < max_lines) {
        uint32_t w = 0u, h = 0u, fmt = 0u;
        feat_menu_bg_get_info(&w, &h, &fmt);
        ln_reset(&l, lines[n++]);
        ln_str(&l, "WALL ready=");
        ln_u32(&l, (uint32_t)feat_menu_bg_is_ready());
        ln_str(&l, " src=");
        ln_u32(&l, w);
        ln_str(&l, "x");
        ln_u32(&l, h);
        ln_str(&l, " fmt=");
        ln_u32(&l, fmt);
        ln_str(&l, " customSFX=");
        ln_u32(&l, feat_sfx_custom_count());
    }

    /* ---- telemetry (the values that tell us why an exit went wrong) ---- */
    if (n < max_lines && ctx && ctx->diag) {
        ln_reset(&l, lines[n++]);
        ln_kv_u32(&l, "menu_entries=", ctx->diag->reserved[4]);
        ln_kv_u32(&l, " reentry=", ctx->diag->reserved[7] & 0xFFFFu);
        ln_kv_u32(&l, " win=", ctx->diag->reserved[7] >> 16);
        ln_kv_hex(&l, " status=", ctx->diag->status);
        ln_kv_hex(&l, " mod_rc=", ctx->diag->mod_rc);
    }
    return n;
}

/* Copy the same report to \LUMINOL\REPORT.TXT; returns 0 on success. */
static int report_export(const luminol_ctx_t *ctx, const luminol_cfg_t *cfg)
{
    if (!ctx || !ctx->file_open || !ctx->file_write || !ctx->file_close)
        return -1;
    char (*lines)[REPORT_LINE_LEN] = g_lines;
    uint32_t n = feat_debug_report_build(ctx, cfg, lines, REPORT_MAX_LINES);

    ui_sd_mkdir(ctx, "LUMINOL");
    s5_file_t f;
    if (ui_sd_open(ctx, &f, "LUMINOL\\REPORT.TXT", 1) < 0) {
        if (ui_sd_open(ctx, &f, "REPORT.TXT", 1) < 0)
            return -2;
    }
    for (uint32_t i = 0u; i < n; i++) {
        uint32_t len = 0u;
        while (lines[i][len] && len < REPORT_LINE_LEN - 2u)
            len++;
        lines[i][len++] = '\r';
        lines[i][len++] = '\n';
        ctx->file_write(&f, lines[i], len);
    }
    ctx->file_close(&f);
    return 0;
}

static void render_report(const luminol_ctx_t *ctx, const luminol_cfg_t *cfg,
                          int tab, const char *status_msg)
{
    char (*lines)[REPORT_LINE_LEN] = g_lines;
    uint32_t n = feat_debug_report_build(ctx, cfg, lines, REPORT_MAX_LINES);

    ui_draw_chrome(NULL, NULL, NULL);

    /* Tabs */
    ui_fill_rect(32u, 92u, 220u, 36u, (tab == 0) ? COL_ROW_SEL : COL_PANEL);
    ui_fill_rect(256u, 92u, 220u, 36u, (tab == 1) ? COL_ROW_SEL : COL_PANEL);
    ui_fill_rect(32u, 92u, 220u, 3u, (tab == 0) ? COL_ACCENT : COL_BORDER);
    ui_fill_rect(256u, 92u, 220u, 3u, (tab == 1) ? COL_ACCENT : COL_BORDER);

    ui_fill_rect(32u, 138u, 896u, 412u, COL_PANEL);
    ui_draw_border(32u, 138u, 896u, 412u, COL_BORDER);

    ui_fdl_frame_t fdl;
    if (ui_fdl_begin(&fdl)) {
        ui_fdl_text(32, 20, 32, COL_ACCENT, "Luminol Debug Report");
        ui_fdl_text(700, 26, 22, COL_TXT_DIM, "SET: export REPORT.TXT");
        ui_fdl_text(52, 100, 20, (tab == 0) ? COL_TXT_HI : COL_TXT_DIM, "STATUS");
        ui_fdl_text(276, 100, 20, (tab == 1) ? COL_TXT_HI : COL_TXT_DIM, "SOUND TABLE");

        if (tab == 0) {
            uint32_t rows = (n < 12u) ? n : 12u;
            for (uint32_t i = 0u; i < rows; i++) {
                ui_fdl_text(48, (int32_t)(150 + i * 30), 19,
                            (i == 0u) ? COL_ACCENT : COL_TXT_HI, lines[i]);
            }
        } else {
            const volatile s5_sound_entry_t *tbl =
                (const volatile s5_sound_entry_t *)SOUND_TABLE_VA;
            char buf[REPORT_LINE_LEN];
            line_t l;
            uint32_t row = 0u;
            for (uint32_t i = 0u; i < SOUND_SLOT_COUNT && row < 11u; i++) {
                uint32_t pcm = (tbl[i].addr & 0x7FFFFFFFu) | 0x80000000u;
                if (pcm < SCRATCH_PHYS_START || pcm >= SCRATCH_PHYS_END)
                    continue;
                ln_reset(&l, buf);
                ln_str(&l, "slot ");
                ln_u32(&l, i);
                ln_str(&l, "  va=");
                ln_hex(&l, tbl[i].addr);
                ln_str(&l, " sz=");
                ln_u32(&l, tbl[i].size);
                ui_fdl_text(48, (int32_t)(150 + row * 30), 19, COL_GREEN, buf);
                row++;
            }
            if (row == 0u)
                ui_fdl_text(48, 150, 19, COL_TXT_DIM,
                            "No slot points into Luminol scratch RAM (all stock).");
        }

        if (status_msg && status_msg[0]) {
            ui_fdl_text(32, (int32_t)LCD_H - 38, 22, COL_ACCENT, status_msg);
        } else {
            ui_fdl_text(32, (int32_t)LCD_H - 38, 20, COL_TXT_DIM,
                        "L/R: Tab    SET: Export to LUMINOL\\REPORT.TXT    BACK: Return");
        }
    }
    ui_fdl_end_sync(&fdl, COL_PANEL);
}

void feat_debug_report_ui(const luminol_ctx_t *ctx, const luminol_cfg_t *cfg)
{
    int tab = 0;
    const char *msg = "Read-only snapshot of live state.";

    ui_wait_release(BTN_SET | BTN_RIGHT);
    uint32_t prev = ui_poll_buttons();
    render_report(ctx, cfg, tab, msg);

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
        } else if (edge & BTN_SET) {
            int rc = report_export(ctx, cfg);
            msg = (rc == 0) ? "Exported to LUMINOL\\REPORT.TXT"
                            : "Export failed (no SD card / no LUMINOL dir)";
        }
        render_report(ctx, cfg, tab, msg);
    }
    ui_wait_release(BTN_BACK | BTN_SET);
}

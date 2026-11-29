/* mod_luminol_menu.c — Luminol Control Center (Phase 5/6 Multi-Page Hub) + 512 B commit-lite.
 *
 * Hooks the official Main Menu entry "原神，启动!" (Online Manual @ 0x068A35A6,
 * inside Setup -> Other, right below Version Display) to open the 960x640
 * FDL-vector-font Luminol Control Center with 5 feature modules:
 *   1. Official Main Menu Translucent Photo Wallpaper (feat_menu_bg.c)
 *   2. 28-Slot Custom WAV Camera Sound Effects Manager (feat_sfx.c)
 *   3. Camera Photo/Video Spec Unlocker: 6K 3:2 / 5.9K 16:9 + Unlimited Rec (feat_spec_unlock.c)
 *   4. In-Camera Real-Time 3D LUT Direct Output (feat_lut.c)
 *   5. On-Camera Debug Report + \LUMINOL\REPORT.TXT export (feat_debug_report.c)
 *
 * Persistence: SD CARD ONLY.
 *   - 64-byte v1 "LMCF" + IEEE CRC32 in \LUMINOL\LUMINOL.CFG
 *     (fallback \LUMINOL.CFG).  Written on every Hub exit when anything changed.
 *   - NAND is never written by Luminol: we do NOT touch the eep_ow RAM shadow
 *     (0x062BA000 / 0x062DA000) either, because the official power-off path
 *     (0x066BFE9A) flushes that whole 640 KiB region to NAND.  Leaving it
 *     untouched is the only way to guarantee zero NAND wear.
 *   - A legacy eep_ow shadow is still *read* once (read-only) so settings made
 *     by older builds survive the upgrade; the next exit writes them to SD.
 */
#include <stddef.h>
#include "luminol_api.h"
#include "luminol_cfg.h"
#include "ui_gfx.h"
#include "feat_debug_report.h"
#include "feat_spec_unlock.h"
#include "feat_sfx.h"
#include "feat_menu_bg.h"
#include "feat_lut.h"

#define FN_ONLINE_MANUAL_ENTER  0x068A35A6u

/* ---- QEMU-only media-timeout workaround ---------------------------------
 * The QEMU pvc03v machine has no SDHCI/card/media model.  The official media
 * state machine at 0x067AFE58 polls for a media event and, after roughly
 * 100 s without one, dispatches event 8 with code 0x201.  That raises the
 * generic "please turn the camera off and on" system-error dialog.  The same
 * timeout occurs with completely stock firmware, so it is an emulator gap,
 * not a Luminol bug.
 *
 * The canonical QEMU harness marks itself by loading the module with
 * drive == 0xFF and pre-staging the "QEMU" descriptor at 0x8F300080.  Only
 * in that exact case we redirect the shared failure dispatch at 0x067B0064
 * to the normal cleanup path so the emulator does not raise the dialog.
 * Real hardware (drive 0/1, no "QEMU" marker) keeps the original code. */
#define FN_MEDIA_ERROR_DISPATCH 0x067B0064u
#define QEMU_STAGE_MAGIC_VA     0x8F300080u
#define QEMU_STAGE_MAGIC        0x554D4551u /* "QEMU" */

static void qemu_media_timeout_workaround(const luminol_ctx_t *ctx)
{
    if (!ctx || !ctx->patch_u16 || ctx->drive != 0xFFu)
        return;
    if (*(const volatile uint32_t *)QEMU_STAGE_MAGIC_VA != QEMU_STAGE_MAGIC)
        return;

    uint32_t patched = 0u;
    /* Shared failure dispatch (0x201/0x302/0x303) -> normal cleanup.
     * This is enough to suppress the emulator's missing-media timeout and
     * leaves the normal media initialization path untouched. */
    if (*(const volatile uint16_t *)FN_MEDIA_ERROR_DISPATCH == 0x6821u &&
        *(const volatile uint16_t *)(FN_MEDIA_ERROR_DISPATCH + 2u) == 0x2008u) {
        ctx->patch_u16(FN_MEDIA_ERROR_DISPATCH, 0xF7FFu);
        ctx->patch_u16(FN_MEDIA_ERROR_DISPATCH + 2u, 0xBFEEu); /* b 0x67B0044 */
        patched |= 2u;
    }
    if (ctx->diag)
        ctx->diag->reserved[6] = 0x514D4544u | (patched << 16); /* "QMED" */
}

static const luminol_ctx_t *g_ctx;
static luminol_cfg_t        g_cfg;
static uint32_t             g_last_exit_cnt;
static uint8_t              g_has_exited;
static uint8_t              g_suppress_left;
static uint32_t             g_suppressed_total;
static uint32_t             g_exit_window;
#define LUMINOL_REENTRY_SUPPRESS_MAX 32u

/* ---- CRC32 & SD-only persistence --------------------------------------- */
static uint32_t cfg_crc32(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0u; i < len; i++) {
        crc ^= data[i];
        for (uint32_t b = 0u; b < 8u; b++) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

static void cfg_set_defaults(luminol_cfg_t *c)
{
    mem_zero(c, sizeof(*c));
    c->magic              = LUMINOL_CFG_MAGIC;
    c->version            = LUMINOL_CFG_VER;
    c->size               = sizeof(luminol_cfg_t);
    c->save_count         = 0u;
    c->focus_beep_mute    = 0u;
    c->menu_theme         = 0u;
    c->boot_diag_badge    = 1u;
    c->persist_mode       = LUMINOL_PERSIST_SD_AUTO; /* legacy field kept for v1 layout; storage is always SD */
    c->demo_flag          = 0u;
    c->menu_bg_enable     = 0u;
    c->menu_bg_opacity    = 0u; /* 25% */
    c->menu_bg_mode       = 0u; /* BG-Blend */
    c->sfx_enable         = 0u;
    c->spec_unlock_enable = 0u;
    c->sfx_slot_mask      = 0u;
    c->lut_enable         = 0u;
    c->lut_mode           = 0u; /* Fast 9x9x33 YUV */
    c->lut_playback_fix   = 0u; /* 0 = Playback Fix ON (default) */
}

static int cfg_validate(const luminol_cfg_t *c)
{
    if (!c || c->magic != LUMINOL_CFG_MAGIC ||
        c->version != LUMINOL_CFG_VER ||
        c->size != sizeof(luminol_cfg_t)) {
        return 0;
    }
    uint32_t calc = cfg_crc32(((const uint8_t *)c) + 16u, sizeof(*c) - 16u);
    return (calc == c->crc32);
}

/* Legacy read-only migration path: older builds stored the same 64-byte record
 * in the eep_ow RAM shadow.  We read it once (never write it) so upgrading does
 * not lose the user's settings.  No NAND access happens here: the shadow is
 * plain RAM that the firmware loaded from NAND at boot. */
static int cfg_load_legacy_shadow(luminol_cfg_t *out)
{
    luminol_cfg_t tmp;
    if (*(const volatile uint16_t *)LUMINOL_EEP_SENTINEL_VA != LUMINOL_EEP_SENTINEL)
        return 0;
    mem_copy(&tmp, (const void *)LUMINOL_EEP_SLOT_VA, sizeof(tmp));
    if (!cfg_validate(&tmp))
        return 0;
    mem_copy(out, &tmp, sizeof(tmp));
    return 1;
}

static int cfg_load_from_sd(const luminol_ctx_t *ctx, luminol_cfg_t *out)
{
    if (!ctx || !ctx->file_open || !ctx->file_read || !ctx->file_close)
        return 0;
    s5_file_t f;
    if (ui_sd_open(ctx, &f, "LUMINOL\\LUMINOL.CFG", 0) < 0) {
        if (ui_sd_open(ctx, &f, "LUMINOL.CFG", 0) < 0)
            return 0;
    }
    luminol_cfg_t tmp;
    mem_zero(&tmp, sizeof(tmp));
    uint32_t got = ctx->file_read(&f, &tmp, sizeof(tmp));
    ctx->file_close(&f);
    if (got != sizeof(tmp) || !cfg_validate(&tmp))
        return 0;
    mem_copy(out, &tmp, sizeof(tmp));
    return 1;
}

static int cfg_save_to_sd(const luminol_ctx_t *ctx, const luminol_cfg_t *c)
{
    if (!ctx || !ctx->file_open || !ctx->file_write || !ctx->file_close || !c)
        return -1;
    /* Ensure \LUMINOL exists on the card before creating a file inside it. */
    ui_sd_mkdir(ctx, "LUMINOL");
    s5_file_t f;
    if (ui_sd_open(ctx, &f, "LUMINOL\\LUMINOL.CFG", 1) < 0) {
        if (ui_sd_open(ctx, &f, "LUMINOL.CFG", 1) < 0)
            return -1;
    }
    uint32_t wr = ctx->file_write(&f, c, sizeof(*c));
    ctx->file_close(&f);
    return (wr == sizeof(*c)) ? 0 : -2;
}

/* Boot loader: SD first, then the legacy eep_ow shadow (read-only).
 * Returns 2 = SD, 1 = legacy shadow, 0 = built-in defaults. */
__attribute__((noinline))
int cfg_load_best(const luminol_ctx_t *ctx, luminol_cfg_t *out)
{
    if (cfg_load_from_sd(ctx, out))
        return 2;
    if (cfg_load_legacy_shadow(out))
        return 1;
    cfg_set_defaults(out);
    return 0;
}

/* Persist to SD only.  Never writes NAND and never touches the eep_ow shadow.
 * Returns 0 on success, >0 when no card is present (RAM copy kept), <0 on error. */
__attribute__((noinline))
int cfg_save_to_sd_store(luminol_cfg_t *c)
{
    if (!c)
        return -1;
    c->magic       = LUMINOL_CFG_MAGIC;
    c->version     = LUMINOL_CFG_VER;
    c->size        = sizeof(luminol_cfg_t);
    c->persist_mode = LUMINOL_PERSIST_SD_AUTO; /* legacy field: storage is always SD */
    c->save_count++;
    c->crc32       = cfg_crc32(((const uint8_t *)c) + 16u, sizeof(*c) - 16u);
    return (cfg_save_to_sd(g_ctx, c) == 0) ? 0 : 1;
}

/* ---- Live feature application & diagnostic mirror ---------------------- */
static void apply_settings(int is_boot)
{
    if (!is_boot)
        feat_sfx_apply_mute(g_cfg.focus_beep_mute != 0u);
    feat_menu_bg_sync_cfg(&g_cfg);

    if (is_boot) {
        if (g_cfg.menu_bg_enable) {
            feat_menu_bg_install_hook(g_ctx);
            feat_menu_bg_load_sd(g_ctx);
        }
        if (g_cfg.sfx_enable)
            feat_sfx_apply_boot(g_ctx, &g_cfg);
        if (g_cfg.spec_unlock_enable)
            feat_spec_unlock_apply(g_ctx, 1, NULL);
        if (g_cfg.lut_enable)
            feat_lut_apply(g_ctx, &g_cfg, NULL);
        /* Mute last at boot so it captures (and later restores) any custom SFX slot 0/1. */
        feat_sfx_apply_mute(g_cfg.focus_beep_mute != 0u);
    }

    if (g_ctx && g_ctx->diag) {
        g_ctx->diag->reserved[0] = 0x554E4D4Cu; /* "LMNU" */
        g_ctx->diag->reserved[1] = g_cfg.save_count;
        g_ctx->diag->reserved[2] =
            ((uint32_t)g_cfg.focus_beep_mute    << 0) |
            ((uint32_t)g_cfg.menu_theme         << 8) |
            ((uint32_t)g_cfg.boot_diag_badge    << 16) |
            ((uint32_t)g_cfg.persist_mode       << 24);
        g_ctx->diag->reserved[3] =
            ((uint32_t)g_cfg.menu_bg_enable     << 0) |
            ((uint32_t)g_cfg.sfx_enable         << 8) |
            ((uint32_t)g_cfg.spec_unlock_enable << 16) |
            ((uint32_t)feat_sfx_custom_count()  << 24);
    }
}

/* ---- Main Control Center Hub UI (6 rows; BACK/电源开关 exits and saves) */
#define MENU_ITEM_COUNT 6

static const char *const k_hub_labels[MENU_ITEM_COUNT] = {
    "Focus Beep Mute",
    "\xE8\x8F\x9C\xE5\x8D\x95\xE8\x83\x8C\xE6\x99\xAF\xE7\xBE\x8E\xE5\x8C\x96 / Menu Wallpaper",
    "\xE6\x8F\x90\xE7\xA4\xBA\xE9\x9F\xB3\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89 / Custom SFX",
    "\xE6\x8B\x8D\xE6\x91\x84\xE8\xA7\x84\xE6\xA0\xBC\xE8\xA7\xA3\xE9\x94\x81 / Spec Unlocker",
    "LUT \xE7\x9B\xB4\xE5\x87\xBA / 3D LUT Direct",
    "\xE8\xAF\x8A\xE6\x96\xAD\xE6\x8A\xA5\x54\x4A / Debug Report",
};

#define HUB_ROW_Y(i)   (122u + (uint32_t)(i) * 55u)
#define HUB_ROW_X      116u
#define HUB_ROW_W      816u
#define HUB_ROW_H      46u

/* Compute the right-hand badge text + colour of row i (cheap, no drawing). */
static void hub_badge(int i, char *b, uint32_t cap, uint32_t *vcol)
{
    char *bend = b + cap;
    b[0] = '\0';
    *vcol = COL_SLATE;

    if (i == 0) {
        str_append(b, bend, g_cfg.focus_beep_mute ? "ON" : "OFF");
        *vcol = g_cfg.focus_beep_mute ? COL_GREEN : COL_SLATE;
    } else if (i == 1) {
        int ready = g_cfg.menu_bg_enable && feat_menu_bg_is_ready();
        str_append(b, bend, ready ? "ON  >" : g_cfg.menu_bg_enable ? "NO IMG >" : "OFF  >");
        *vcol = ready ? COL_GREEN : g_cfg.menu_bg_enable ? COL_AMBER : COL_SLATE;
    } else if (i == 2) {
        uint32_t sfx_cnt = feat_sfx_custom_count();
        char *p = str_append_u32(b, bend, sfx_cnt);
        str_append(p, bend, "/28  >");
        *vcol = (sfx_cnt > 0u) ? COL_GREEN : COL_SLATE;
    } else if (i == 3) {
        spec_unlock_status_t spec_st;
        feat_spec_unlock_inspect(&spec_st);
        str_append(b, bend, spec_st.unlocked ? "6K ON >" : "STOCK >");
        *vcol = spec_st.unlocked ? COL_GREEN : COL_SLATE;
    } else if (i == 4) {
        lut_status_t lut_st;
        feat_lut_inspect(&lut_st);
        str_append(b, bend, lut_st.enabled ? (lut_st.mode ? "EXACT >" : "FAST  >") : "OFF   >");
        *vcol = lut_st.enabled ? COL_GREEN : COL_SLATE;
    } else {
        str_append(b, bend, "OPEN >");
        *vcol = COL_ACCENT;
    }
}

static void hub_fill_row(int i, int sel, uint32_t vcol)
{
    uint32_t y = HUB_ROW_Y(i);
    ui_fill_rect(HUB_ROW_X, y, HUB_ROW_W, HUB_ROW_H, (i == sel) ? COL_ROW_SEL : COL_PANEL);
    if (i == sel)
        ui_fill_rect(HUB_ROW_X, y, 6u, HUB_ROW_H, COL_ACCENT);
    ui_fill_rect(736u, y + 6u, 180u, 34u, vcol);
}

static void hub_text_row(int i, int sel, const char *badge)
{
    int32_t y = 122 + i * 55;
    ui_fdl_text(138, y + 9, 24, (i == sel) ? COL_TXT_HI : COL_TXT_DIM, k_hub_labels[i]);
    ui_fdl_text(750, y + 12, 20, COL_BG, badge);
}

/* Header status strip ("SD SAVES: N [UNSAVED]") and footer hint line. */
static void hub_text_status(int dirty, const char *status_msg)
{
    char num[12];
    u32_to_dec(g_cfg.save_count, num);
    ui_fdl_text(124, 88, 21, COL_TXT_DIM, "SD SAVES:");
    ui_fdl_text(286, 88, 21, COL_ACCENT, num);
    ui_fdl_text(350, 88, 21, dirty ? COL_AMBER : COL_GREEN, dirty ? "[UNSAVED]" : "[SYNCED]");

    if (status_msg && status_msg[0]) {
        ui_fdl_text(32, (int32_t)LCD_H - 38, 22, COL_ACCENT, status_msg);
    } else {
        ui_fdl_text(32, (int32_t)LCD_H - 38, 20, COL_TXT_DIM,
                    "UP/DN: Select   SET/RIGHT: Open   BACK/Q: Save & Exit");
    }
}

/* Render the Hub.  prev_sel < 0 (or no known GPU target buffer) => FULL redraw
 * (entry / return from a sub-page).  Otherwise INCREMENTAL: only the header
 * strip, the footer bar and the rows `sel` and `prev_sel` are repainted and
 * mirrored to the other buffer (~90% less CPU fill/copy + 4-8 GPU text draws
 * instead of ~25). */
static void render_main_menu(int sel, int dirty, const char *status_msg, int prev_sel)
{
    char badges[MENU_ITEM_COUNT][24];
    uint32_t bcols[MENU_ITEM_COUNT];
    int full = (prev_sel < 0) || (ui_last_drawn_fb() < 0);

    if (full) {
        for (int i = 0; i < MENU_ITEM_COUNT; i++)
            hub_badge(i, badges[i], sizeof(badges[i]), &bcols[i]);

        ui_draw_chrome(NULL, NULL, NULL);

        /* Left sidebar tab indicator */
        ui_fill_rect(0u, 78u, 96u, LCD_H - 134u, COL_SIDEBAR);
        ui_fill_rect(0u, 108u, 6u, 72u, COL_ACCENT);
        ui_fill_rect(6u, 108u, 90u, 72u, COL_ROW_SEL);

        for (int i = 0; i < MENU_ITEM_COUNT; i++)
            hub_fill_row(i, sel, bcols[i]);

        ui_fdl_frame_t fdl;
        if (ui_fdl_begin(&fdl)) {
            ui_fdl_text(32, 20, 34, COL_ACCENT, "LUMINOL CONTROL CENTER");
            ui_fdl_text(800, 25, 24, COL_TXT_HI, "S5 v2.6");
            ui_fdl_text(30, 118, 22, COL_ACCENT, "LMN");
            ui_fdl_text(26, 148, 20, COL_TXT_HI, "MENU");
            for (int i = 0; i < MENU_ITEM_COUNT; i++)
                hub_text_row(i, sel, badges[i]);
            hub_text_status(dirty, status_msg);
        }
        ui_fdl_end_sync(&fdl, COL_PANEL);
        return;
    }

    /* ---- incremental path ---- */
    ui_rect_t rects[4];
    uint32_t nr = 0u;
    int rows[2] = { sel, (prev_sel != sel) ? prev_sel : -1 };

    ui_wait_gpu();

    /* header status strip (screen background between the accent line and row 0) */
    ui_fill_rect(HUB_ROW_X, 80u, 420u, 38u, COL_BG);
    rects[nr++] = (ui_rect_t){ HUB_ROW_X, 80u, 420u, 38u };
    /* footer bar */
    ui_fill_rect(0, LCD_H - 56u, LCD_W, 56u, COL_PANEL);
    ui_fill_rect(0, LCD_H - 56u, LCD_W, 2u, COL_BORDER);
    rects[nr++] = (ui_rect_t){ 0u, (uint16_t)(LCD_H - 56u), (uint16_t)LCD_W, 56u };

    for (int k = 0; k < 2; k++) {
        int i = rows[k];
        if (i < 0 || i >= MENU_ITEM_COUNT)
            continue;
        hub_badge(i, badges[i], sizeof(badges[i]), &bcols[i]);
        hub_fill_row(i, sel, bcols[i]);
        rects[nr++] = (ui_rect_t){ HUB_ROW_X, (uint16_t)HUB_ROW_Y(i), HUB_ROW_W, HUB_ROW_H };
    }

    ui_fdl_frame_t fdl;
    if (ui_fdl_begin(&fdl)) {
        for (int k = 0; k < 2; k++) {
            int i = rows[k];
            if (i >= 0 && i < MENU_ITEM_COUNT)
                hub_text_row(i, sel, badges[i]);
        }
        hub_text_status(dirty, status_msg);
    }
    ui_fdl_end_sync_rects(&fdl, rects, nr);
}

/* ---- Hook target replacing OnlineManual_Enter (0x068A35A6) ------------- */
static void luminol_menu_enter(int sel_arg __attribute__((unused)),
                               int flag_arg __attribute__((unused)))
{
    /* Swallow the stale SET events the official UI queue replays right after we
     * exit (the official key pipeline queues EVERY SET press made inside the
     * Hub, so there can be many).  The window is time-based, but fail-safe:
     *   - exit-time self-check: if the counter did not advance across the exit
     *     sleep it is frozen on this hardware -> suppression is disabled;
     *   - the window is clamped to what the self-check measured;
     *   - at most LUMINOL_REENTRY_SUPPRESS_MAX calls are ever swallowed per exit.
     * (Real-HW report: after one exit the entry did nothing until battery pull.)
     * Telemetry: diag.reserved[7] = (last_delta>>10)<<16 | total_suppressed. */
    if (g_has_exited && g_suppress_left > 0u) {
        uint32_t delta = (uint32_t)(ui_now32() - g_last_exit_cnt);
        if (delta < g_exit_window) {
            g_suppress_left--;
            g_suppressed_total++;
            if (g_ctx && g_ctx->diag) {
                uint32_t d = delta >> 10;
                g_ctx->diag->reserved[7] = ((d > 0xFFFFu ? 0xFFFFu : d) << 16) |
                                           (g_suppressed_total & 0xFFFFu);
            }
            return;
        }
    }
    g_suppress_left = 0u;

    if (g_ctx && g_ctx->diag)
        g_ctx->diag->reserved[4]++;

    if (g_cfg.spec_unlock_enable)
        feat_spec_unlock_apply(g_ctx, 1, NULL);

    feat_menu_bg_set_suspended(1);
    ui_wait_release(BTN_SET);

    int sel = 0;
    int dirty = 0;
    const char *msg = NULL;
    uint32_t prev = ui_poll_buttons();
    int last_sel = sel;      /* row painted last (for incremental redraw) */
    int need_full = 0;       /* set after a sub-page returns: its pixels replaced the Hub */
    render_main_menu(sel, dirty, msg, -1);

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
        if (edge & BTN_UP) {
            sel = (sel + MENU_ITEM_COUNT - 1) % MENU_ITEM_COUNT;
        } else if (edge & BTN_DOWN) {
            sel = (sel + 1) % MENU_ITEM_COUNT;
        } else if (edge & (BTN_LEFT | BTN_RIGHT | BTN_SET)) {
            if (sel == 0) {
                g_cfg.focus_beep_mute ^= 1u;
                dirty = 1;
                apply_settings(0);
            } else if (sel == 1 && (edge & (BTN_SET | BTN_RIGHT))) {
                if (feat_menu_bg_ui(g_ctx, &g_cfg)) {
                    dirty = 1;
                    apply_settings(0);
                }
                prev = ui_poll_buttons();
                need_full = 1;
            } else if (sel == 2 && (edge & (BTN_SET | BTN_RIGHT))) {
                if (feat_sfx_ui(g_ctx, &g_cfg)) {
                    dirty = 1;
                    apply_settings(0);
                }
                prev = ui_poll_buttons();
                need_full = 1;
            } else if (sel == 3 && (edge & (BTN_SET | BTN_RIGHT))) {
                if (feat_spec_unlock_ui(g_ctx, &g_cfg)) {
                    dirty = 1;
                    apply_settings(0);
                }
                prev = ui_poll_buttons();
                need_full = 1;
            } else if (sel == 4 && (edge & (BTN_SET | BTN_RIGHT))) {
                if (feat_lut_ui(g_ctx, &g_cfg)) {
                    dirty = 1;
                    apply_settings(0);
                }
                prev = ui_poll_buttons();
                need_full = 1;
            } else if (sel == 5 && (edge & (BTN_SET | BTN_RIGHT))) {
                feat_debug_report_ui(g_ctx, &g_cfg);
                prev = ui_poll_buttons();
                need_full = 1;
            }
        } else if (edge & BTN_BACK) {
            /* Leaving the Hub IS the save point: the config goes to SD (never
             * NAND, never the eep_ow shadow).  Stay silent on success; warn only
             * when it did not reach the card, because that is when the change
             * will not survive a power cycle. */
            if (dirty) {
                int rc = cfg_save_to_sd_store(&g_cfg);
                dirty = 0;
                apply_settings(0);
                if (rc != 0) {
                    render_main_menu(sel, 0,
                        (rc > 0) ? "No SD card: this change is RAM-only!"
                                 : "SD write error: this change is RAM-only!", sel);
                    /* Bounded hold (~0.6 s) so the warning is readable but the
                     * exit is never blocked: a long ui_sleep_ticks() here froze
                     * the UI task and the official menu never repainted. */
                    for (int i = 0; i < 30; i++)
                        ui_sleep_ticks(2u);
                }
            }
            break;
        }

        render_main_menu(sel, dirty, msg, need_full ? -1 : last_sel);
        last_sel = sel;
        need_full = 0;
    }

    /* Any exit path (BACK, Q.MENU, power switch) persists to SD. */
    if (dirty) {
        (void)cfg_save_to_sd_store(&g_cfg);
        dirty = 0;
    }

    /* Re-arm blending before the official menu repaint so the first
     * post-exit frame already carries the wallpaper (p5_8d/p5_9).  The strict
     * page-marker and two-blue-line guards keep Live View untouched. */
    feat_menu_bg_set_suspended(0);

    ui_wait_release(BTN_BACK | BTN_SET);
    {
        uint32_t c0 = ui_now32();
        ui_sleep_ticks(30u);
        uint32_t c1 = ui_now32();
        uint32_t advanced = (uint32_t)(c1 - c0);
        uint32_t freq = ui_timer_freq();
        uint32_t window = (freq > 0u) ? freq : 24000000u; /* ~1.0 s */
        if (advanced != 0u && advanced < 0x10000000u) {
            uint32_t measured = advanced * 64u;          /* sleep(30) x64 ~ 2 s upper bound */
            if (measured > advanced && measured < window)
                window = measured;
            g_exit_window = window;
            g_last_exit_cnt = c1;
            g_has_exited = 1u;
            g_suppress_left = LUMINOL_REENTRY_SUPPRESS_MAX;
        } else {
            g_has_exited = 0u; /* counter frozen/insane: never suppress (cannot lock out) */
            g_suppress_left = 0u;
        }
        if (g_ctx && g_ctx->diag)
            g_ctx->diag->reserved[7] = (advanced > 0xFFFFFu ? 0xFFFFu : (advanced >> 4)) << 16 |
                                       (g_suppressed_total & 0xFFFFu);
    }
}

/* ---- Module Entry Point ------------------------------------------------ */
__attribute__((section(".text.entry")))
int luminol_main(const luminol_ctx_t *ctx)
{
    if (!ctx || ctx->api_ver != LUMINOL_API_VER)
        return -1;
    g_ctx = ctx;

    /* 0. QEMU-only: suppress the emulator's missing-media timeout so long
     *    Hub sessions do not inherit the generic system-error dialog. */
    qemu_media_timeout_workaround(ctx);

    /* 1. Snapshot stock 28-entry sound table before any modification */
    feat_sfx_init();

    /* 2. Load newest valid v1 LMCF settings from SD (\LUMINOL\LUMINOL.CFG) or eep_ow */
    int loaded = cfg_load_best(ctx, &g_cfg);

    /* 3. Apply boot-time settings (mute, wallpaper+hooks, custom WAV SFX, OpenGate, LUT) */
    apply_settings(1);

    /* 4. Hook Setup -> Other -> "原神，启动!" (OnlineManual_Enter @ 0x068A35A6) */
    if (ctx->hook_thumb_ldr) {
        ctx->hook_thumb_ldr(FN_ONLINE_MANUAL_ENTER, (uint32_t)luminol_menu_enter);
    }

    if (ctx->diag) {
        ctx->diag->reserved[4] = (uint32_t)loaded;
        ctx->diag->reserved[5] = FN_ONLINE_MANUAL_ENTER;
    }
    return 0x20261127;
}

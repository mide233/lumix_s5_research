/* mod_luminol_menu.c — Luminol Control Center (Phase 5/6 Multi-Page Hub) + 512 B commit-lite.
 *
 * Hooks the official Main Menu entry "原神，启动!" (Online Manual @ 0x068A35A6,
 * inside Setup -> Other, right below Version Display) to open the 960x640
 * FDL-vector-font Luminol Control Center with 5 feature modules:
 *   1. Official Main Menu Translucent Photo Wallpaper (feat_menu_bg.c)
 *   2. 28-Slot Custom WAV Camera Sound Effects Manager (feat_sfx.c)
 *   3. Camera Photo/Video Spec Unlocker: 6K 3:2 / 5.9K 16:9 + Unlimited Rec (feat_spec_unlock.c)
 *   4. In-Camera Real-Time 3D LUT Direct Output (feat_lut.c)
 *   5. On-Camera 8 MiB Scratch RAM Memory Diagnostics Viewer (feat_mem_diag.c)
 *
 * Persistence:
 *   - 64-byte v1 "LMCF" + IEEE CRC32 in official eep_ow sector +0x1A000 (page 208)
 *     (0x062BA000..0x062BA1FD, strictly preserving sentinel 0xDF19 @ 0x062BA1FE).
 *   - Default mode is RAM ONLY (persist_mode=1). Explicit EEP LITE mode (persist_mode=0)
 *     writes ONLY the two 512 B page-208 sectors (A @ 0x40DBA000 & B @ 0x40DDA000) via
 *     official FN_RAM_TO_FLASH (0x06809784) under the eep mutex, avoiding the 640 KiB
 *     official commit 0x068324CB and zero-touching history/lens_hist.
 */
#include <stddef.h>
#include "luminol_api.h"
#include "luminol_cfg.h"
#include "ui_gfx.h"
#include "feat_mem_diag.h"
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

/* ---- CRC32 & Official eep_ow persistence ------------------------------- */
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
    c->persist_mode       = 1u; /* safe default: RAM ONLY, no NAND commit */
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

static int cfg_load_from_eep(luminol_cfg_t *out)
{
    luminol_cfg_t tmp;
    mem_copy(&tmp, (const void *)LUMINOL_EEP_SLOT_VA, sizeof(tmp));
    if (tmp.magic != LUMINOL_CFG_MAGIC ||
        tmp.version != LUMINOL_CFG_VER ||
        tmp.size != sizeof(luminol_cfg_t)) {
        return 0;
    }
    uint32_t calc = cfg_crc32(((const uint8_t *)&tmp) + 16u, sizeof(tmp) - 16u);
    if (calc != tmp.crc32)
        return 0;
    mem_copy(out, &tmp, sizeof(tmp));
    return 1;
}

typedef int  (*ram_to_flash_fn)(const void *src_ram, uint32_t dst_ap, uint32_t len);
typedef int  (*eep_mtx_fn)(uint32_t mtx);
typedef void (*dcache_clean_fn)(uint32_t addr, uint32_t len);

/* Safe 512 B commit-lite: writes ONLY eep_ow page 208 (+0x1A000, 512 B incl.
 * intact +0x1FE sentinel 0xDF19) to both NAND A (0x40DBA000) and B (0x40DDA000).
 * Never touches history (0x20A0000) or lens_hist (0x20E0000). */
static int cfg_commit_lite_nand(void)
{
    if (*(const volatile uint16_t *)LUMINOL_EEP_SENTINEL_VA != LUMINOL_EEP_SENTINEL)
        return -1;

    dcache_clean_fn clean = (dcache_clean_fn)FN_DCACHE_CLEAN;
    clean(LUMINOL_EEP_SLOT_VA, LUMINOL_EEP_SECTOR_SIZE);
    __asm volatile("dsb sy" ::: "memory");

    uint32_t mtx = *(const volatile uint32_t *)EEP_MUTEX_PTR_VA;
    int locked = (mtx >= 1u && mtx <= 0x7FFEu);
    if (locked)
        ((eep_mtx_fn)FN_EEP_MUTEX_LOCK)(mtx);

    ram_to_flash_fn wr = (ram_to_flash_fn)FN_RAM_TO_FLASH;
    int rc_a = wr((const void *)LUMINOL_EEP_SLOT_VA,
                  LUMINOL_EEP_A_FLASH_AP, LUMINOL_EEP_SECTOR_SIZE);
    int rc_b = wr((const void *)LUMINOL_EEP_SLOT_VA,
                  LUMINOL_EEP_B_FLASH_AP, LUMINOL_EEP_SECTOR_SIZE);

    if (locked)
        ((eep_mtx_fn)FN_EEP_MUTEX_UNLOCK)(mtx);

    return (rc_a == 0 && rc_b == 0) ? 0 : -2;
}

__attribute__((noinline))
int cfg_save_to_eep(luminol_cfg_t *c, int commit_nand)
{
    if (*(const volatile uint16_t *)LUMINOL_EEP_SENTINEL_VA != LUMINOL_EEP_SENTINEL)
        return -1;

    c->magic   = LUMINOL_CFG_MAGIC;
    c->version = LUMINOL_CFG_VER;
    c->size    = sizeof(luminol_cfg_t);
    c->save_count++;
    c->crc32   = cfg_crc32(((const uint8_t *)c) + 16u, sizeof(*c) - 16u);

    mem_copy((void *)LUMINOL_EEP_SLOT_VA, c, sizeof(*c));
    /* Keep RAM B shadow synchronized when its page-208 sentinel is valid. */
    if (*(const volatile uint16_t *)LUMINOL_EEP_B_SENTINEL_VA == LUMINOL_EEP_SENTINEL)
        mem_copy((void *)LUMINOL_EEP_B_SLOT_VA, c, sizeof(*c));

    if (commit_nand && c->persist_mode == 0u)
        return cfg_commit_lite_nand();
    return 0;
}

/* ---- Live feature application & diagnostic mirror ---------------------- */
static void apply_settings(int is_boot)
{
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

/* ---- Main Control Center Hub UI (8 rows; Row 0 = Focus Beep Mute, Row 7 = Save & Exit) */
#define MENU_ITEM_COUNT 8

static void render_main_menu(int sel, int dirty, const char *status_msg)
{
    spec_unlock_status_t spec_st;
    feat_spec_unlock_inspect(&spec_st);
    lut_status_t lut_st;
    feat_lut_inspect(&lut_st);
    uint32_t sfx_cnt = feat_sfx_custom_count();

    ui_draw_chrome(NULL, NULL, NULL);

    /* Left sidebar tab indicator */
    ui_fill_rect(0u, 78u, 96u, LCD_H - 134u, COL_SIDEBAR);
    ui_fill_rect(0u, 108u, 6u, 72u, COL_ACCENT);
    ui_fill_rect(6u, 108u, 90u, 72u, COL_ROW_SEL);

    static const char *const labels[MENU_ITEM_COUNT] = {
        "Focus Beep Mute",
        "\xE8\x8F\x9C\xE5\x8D\x95\xE8\x83\x8C\xE6\x99\xAF\xE7\xBE\x8E\xE5\x8C\x96 / Menu Wallpaper",
        "\xE6\x8F\x90\xE7\xA4\xBA\xE9\x9F\xB3\xE8\x87\xAA\xE5\xAE\x9A\xE4\xB9\x89 / Custom SFX",
        "\xE6\x8B\x8D\xE6\x91\x84\xE8\xA7\x84\xE6\xA0\xBC\xE8\xA7\xA3\xE9\x94\x81 / Spec Unlocker",
        "LUT \xE7\x9B\xB4\xE5\x87\xBA / 3D LUT Direct",
        "\xE5\x86\x85\xE5\xAD\x98\xE8\xAF\x8A\xE6\x96\xAD / Memory Diagnostics",
        "Persistence Backend",
        "Save to eep_ow & Exit",
    };

    char badges[MENU_ITEM_COUNT][24];
    uint32_t bcols[MENU_ITEM_COUNT];

    for (int i = 0; i < MENU_ITEM_COUNT; i++) {
        uint32_t y = 122u + (uint32_t)i * 55u;
        ui_fill_rect(116u, y, 816u, 46u, (i == sel) ? COL_ROW_SEL : COL_PANEL);
        if (i == sel)
            ui_fill_rect(116u, y, 6u, 46u, COL_ACCENT);

        char *b = badges[i];
        char *bend = b + sizeof(badges[i]);
        b[0] = '\0';
        uint32_t vcol = COL_SLATE;

        if (i == 0) {
            str_append(b, bend, g_cfg.focus_beep_mute ? "ON" : "OFF");
            vcol = g_cfg.focus_beep_mute ? COL_GREEN : COL_SLATE;
        } else if (i == 1) {
            str_append(b, bend, (g_cfg.menu_bg_enable && feat_menu_bg_is_ready()) ? "ON  >"
                              : g_cfg.menu_bg_enable ? "NO IMG >" : "OFF  >");
            vcol = (g_cfg.menu_bg_enable && feat_menu_bg_is_ready()) ? COL_GREEN
                 : g_cfg.menu_bg_enable ? COL_AMBER : COL_SLATE;
        } else if (i == 2) {
            char *p = str_append_u32(b, bend, sfx_cnt);
            str_append(p, bend, "/28  >");
            vcol = (sfx_cnt > 0u) ? COL_GREEN : COL_SLATE;
        } else if (i == 3) {
            str_append(b, bend, spec_st.unlocked ? "6K ON >" : "STOCK >");
            vcol = spec_st.unlocked ? COL_GREEN : COL_SLATE;
        } else if (i == 4) {
            str_append(b, bend, lut_st.enabled ? (lut_st.mode ? "EXACT >" : "FAST  >") : "OFF   >");
            vcol = lut_st.enabled ? COL_GREEN : COL_SLATE;
        } else if (i == 5) {
            str_append(b, bend, "8 MiB >");
            vcol = COL_ACCENT;
        } else if (i == 6) {
            str_append(b, bend, (g_cfg.persist_mode == 0u) ? "EEP LITE" : "RAM ONLY");
            vcol = (g_cfg.persist_mode == 0u) ? COL_GREEN : COL_AMBER;
        } else {
            str_append(b, bend, "[ENTER]");
            vcol = COL_ACCENT;
        }
        bcols[i] = vcol;
        ui_fill_rect(736u, y + 6u, 180u, 34u, vcol);
    }

    ui_fdl_frame_t fdl;
    if (ui_fdl_begin(&fdl)) {
        ui_fdl_text(32, 20, 34, COL_ACCENT, "LUMINOL CONTROL CENTER");
        ui_fdl_text(800, 25, 24, COL_TXT_HI, "S5 v2.6");

        ui_fdl_text(30, 118, 22, COL_ACCENT, "LMN");
        ui_fdl_text(26, 148, 20, COL_TXT_HI, "MENU");

        char num[12];
        u32_to_dec(g_cfg.save_count, num);
        ui_fdl_text(124, 88, 21, COL_TXT_DIM, "eep_ow SAVES:");
        ui_fdl_text(286, 88, 21, COL_ACCENT, num);
        ui_fdl_text(350, 88, 21,
                    dirty ? COL_AMBER : COL_GREEN,
                    dirty ? "[UNSAVED]" : "[SYNCED]");

        for (int i = 0; i < MENU_ITEM_COUNT; i++) {
            int32_t y = 122 + i * 55;
            ui_fdl_text(138, y + 9, 24, (i == sel) ? COL_TXT_HI : COL_TXT_DIM, labels[i]);
            ui_fdl_text(750, y + 12, 20, COL_BG, badges[i]);
        }

        if (status_msg && status_msg[0]) {
            ui_fdl_text(32, (int32_t)LCD_H - 38, 22, COL_ACCENT, status_msg);
        } else {
            ui_fdl_text(32, (int32_t)LCD_H - 38, 20, COL_TXT_DIM,
                        "UP/DN: Select   SET/RIGHT: Open/Toggle   BACK/Q: Exit");
        }
    }
    ui_fdl_end_sync(&fdl, COL_PANEL);
    (void)bcols;
}

/* ---- Hook target replacing OnlineManual_Enter (0x068A35A6) ------------- */
static void luminol_menu_enter(int sel_arg __attribute__((unused)),
                               int flag_arg __attribute__((unused)))
{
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
    render_main_menu(sel, dirty, msg);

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
            } else if (sel == 2 && (edge & (BTN_SET | BTN_RIGHT))) {
                if (feat_sfx_ui(g_ctx, &g_cfg)) {
                    dirty = 1;
                    apply_settings(0);
                }
                prev = ui_poll_buttons();
            } else if (sel == 3 && (edge & (BTN_SET | BTN_RIGHT))) {
                if (feat_spec_unlock_ui(g_ctx, &g_cfg)) {
                    dirty = 1;
                    apply_settings(0);
                }
                prev = ui_poll_buttons();
            } else if (sel == 4 && (edge & (BTN_SET | BTN_RIGHT))) {
                if (feat_lut_ui(g_ctx, &g_cfg)) {
                    dirty = 1;
                    apply_settings(0);
                }
                prev = ui_poll_buttons();
            } else if (sel == 5 && (edge & (BTN_SET | BTN_RIGHT))) {
                feat_mem_diag_ui(g_ctx, &g_cfg);
                prev = ui_poll_buttons();
            } else if (sel == 6) {
                g_cfg.persist_mode ^= 1u;
                dirty = 1;
                apply_settings(0);
            } else if (sel == 7 && (edge & BTN_SET)) {
                int commit_nand = (g_cfg.persist_mode == 0u);
                render_main_menu(sel, dirty, commit_nand
                    ? "Saving 512B commit-lite to eep_ow A+B..."
                    : "Saving to RAM shadow (no NAND write)...");
                int rc = cfg_save_to_eep(&g_cfg, 1);
                dirty = 0;
                apply_settings(0);
                render_main_menu(sel, dirty,
                    rc == -1 ? "eep_ow sentinel error!"
                    : (rc != 0 ? "eep_ow write error (RAM kept)!"
                    : (commit_nand ? "Saved 512B to eep_ow! Returning..."
                                   : "Saved to RAM! Returning...")));
                ui_sleep_ticks(30u);
                break;
            }
        } else if (edge & BTN_BACK) {
            /* Never auto-commit to NAND on BACK.  A 64 B config change would
             * otherwise trigger the official 640 KiB eep/history/lens flush.
             * Only the explicit Save & Exit row may commit when the user has
             * selected EEP_OW A/B mode. */
            dirty = 0;
            break;
        }

        render_main_menu(sel, dirty, msg);
    }

    /* Re-arm blending before the official menu repaint so the first
     * post-exit frame already carries the wallpaper (p5_8d/p5_9).  The strict
     * page-marker and two-blue-line guards keep Live View untouched. */
    feat_menu_bg_set_suspended(0);

    ui_wait_release(BTN_BACK | BTN_SET);
    ui_sleep_ticks(30u);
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

    /* 2. Load persistent v1 LMCF settings from official eep_ow sector +0x1A000 */
    int loaded = cfg_load_from_eep(&g_cfg);
    if (!loaded)
        cfg_set_defaults(&g_cfg);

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

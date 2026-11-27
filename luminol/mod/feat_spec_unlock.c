/* feat_spec_unlock.c — OpenGate 6K 3:2 / 5.9K 16:9 + Unlimited Recording Unlocker.
 *
 * Reference: playground/Lumix_Tool/app/python/s5focus.py (rileydeacon/s5-unlocker,
 * MC801 DC-S5 V2.90). Strictly verifies 13 firmware anchors before touching any
 * of the 19 volatile RAM halfwords. Code patch at 0x068261B6 uses ctx->patch_u16()
 * for full 4-core ARMv7 D-Cache clean + I-Cache/BP invalidate.
 */
#include <stddef.h>
#include "feat_spec_unlock.h"
#include "ui_gfx.h"

typedef struct {
    uint32_t va;
    uint16_t allow0;
    uint16_t allow1;
    uint8_t  region; /* 0=ROM/code, 1=0x08A68Cxx NTSC MOV tpl, 2=0x08A684xx live UI */
} anchor_t;

typedef struct {
    uint32_t va;
    uint16_t unlocked_val;
    uint16_t stock_val;
    uint8_t  is_code; /* 1 -> must use ctx->patch_u16 (4-core cache flush) */
    uint8_t  region;  /* 0=ROM/code, 1=0x08A68Cxx NTSC MOV tpl, 2=0x08A684xx live UI */
} patch_hw_t;

static const anchor_t k_anchors[13] = {
    { 0x066B493Au, 0x2801u, 0x2801u, 0u },
    { 0x066B493Eu, 0xB2E0u, 0xB2E0u, 0u },
    { 0x066B4952u, 0x486Bu, 0x486Bu, 0u },
    { 0x066B4956u, 0xBD10u, 0xBD10u, 0u },
    { 0x06F15E8Cu, 0x00CEu, 0x00CEu, 0u },
    { 0x06F15E98u, 0xFFFFu, 0xFFFFu, 0u },
    { 0x07089604u, 0x00CEu, 0x00CEu, 0u },
    { 0x07089634u, 0xFFFFu, 0xFFFFu, 0u },
    { 0x068261B4u, 0x460Du, 0x460Du, 0u },
    { 0x068261B6u, 0x4628u, 0x2000u, 0u },
    { 0x068261B8u, 0xE8BDu, 0xE8BDu, 0u },
    /* Runtime RAM menu tables (0x08A68xxx) */
    { 0x08A68C4Cu, 0x00CEu, 0x00CEu, 1u },
    { 0x08A6844Cu, 0x00CEu, 0x00CEu, 2u },
};

static const patch_hw_t k_patches[19] = {
    /* 1) NTSC validator whitelist (0x06F15E30 tail) */
    { 0x06F15E90u, 0x00F1u, 0x00D1u, 0u, 0u },
    { 0x06F15E92u, 0x80F1u, 0x80D1u, 0u, 0u },
    { 0x06F15E94u, 0x00EDu, 0x00D2u, 0u, 0u },
    { 0x06F15E96u, 0x80EDu, 0x80D2u, 0u, 0u },
    /* 2) Master ROM-in-RAM MOV template (0x07089524 tail) */
    { 0x07089614u, 0x00F1u, 0x00D1u, 0u, 0u },
    { 0x0708961Cu, 0x80F1u, 0x80D1u, 0u, 0u },
    { 0x07089624u, 0x00EDu, 0x00D2u, 0u, 0u },
    { 0x0708962Cu, 0x80EDu, 0x80D2u, 0u, 0u },
    /* 3) Unlimited recording cap in limited modes (0x06826102 returns 0) */
    { 0x068261B6u, 0x2000u, 0x4628u, 1u, 0u },
    /* 4) Active NTSC MOV source template (0x08A68B6C tail) */
    { 0x08A68C5Cu, 0x00F1u, 0x00D1u, 0u, 1u },
    { 0x08A68C64u, 0x80F1u, 0x80D1u, 0u, 1u },
    { 0x08A68C6Cu, 0x00EDu, 0x00D2u, 0u, 1u },
    { 0x08A68C74u, 0x80EDu, 0x80D2u, 0u, 1u },
    /* 5) Live UI menu table (0x08A6836C tail, only when currently in NTSC MOV) */
    { 0x08A6845Cu, 0x00F1u, 0x00D1u, 0u, 2u },
    { 0x08A6845Eu, 0x0104u, 0x0104u, 0u, 2u },
    { 0x08A68464u, 0x80F1u, 0x80D1u, 0u, 2u },
    { 0x08A6846Cu, 0x00EDu, 0x00D2u, 0u, 2u },
    { 0x08A6846Eu, 0x0104u, 0x0104u, 0u, 2u },
    { 0x08A68474u, 0x80EDu, 0x80D2u, 0u, 2u },
};

static int region_enabled(uint8_t region, const spec_unlock_status_t *st)
{
    if (region == 0u) return st->rom_supported;
    if (region == 1u) return st->ntsc_tpl_ok;
    return st->live_mov_ok;
}

void feat_spec_unlock_inspect(spec_unlock_status_t *out)
{
    mem_zero(out, sizeof(*out));
    out->total_anchors = 13u;

    uint8_t rom_ok = 1u;
    uint8_t ntsc_ok = 1u;
    uint8_t live_ok = 1u;
    for (uint32_t i = 0u; i < 13u; i++) {
        uint16_t v = *(const volatile uint16_t *)k_anchors[i].va;
        if (v == k_anchors[i].allow0 || v == k_anchors[i].allow1) {
            out->verified_anchors++;
        } else {
            if (k_anchors[i].region == 0u) {
                rom_ok = 0u;
                if (out->fail_addr == 0u) {
                    out->fail_addr = k_anchors[i].va;
                    out->fail_val = v;
                }
            } else if (k_anchors[i].region == 1u) {
                ntsc_ok = 0u;
            } else {
                live_ok = 0u;
            }
        }
    }
    out->rom_supported = rom_ok;
    out->ntsc_tpl_ok   = (uint8_t)(rom_ok && ntsc_ok);
    out->live_mov_ok   = (uint8_t)(rom_ok && live_ok);
    out->supported     = rom_ok;

    for (uint32_t i = 0u; i < 19u; i++) {
        if (!region_enabled(k_patches[i].region, out))
            continue;
        out->total_patches++;
        uint16_t v = *(const volatile uint16_t *)k_patches[i].va;
        if (v == k_patches[i].unlocked_val)
            out->unlocked_words++;
    }
    out->unlocked = (out->supported && out->total_patches > 0u &&
                     out->unlocked_words == out->total_patches) ? 1u : 0u;
}

int feat_spec_unlock_apply(const luminol_ctx_t *ctx, int enable, spec_unlock_status_t *out_st)
{
    spec_unlock_status_t st;
    feat_spec_unlock_inspect(&st);
    if (!st.rom_supported) {
        if (out_st) *out_st = st;
        return -1;
    }

    for (uint32_t i = 0u; i < 19u; i++) {
        if (!region_enabled(k_patches[i].region, &st))
            continue;
        uint16_t target = enable ? k_patches[i].unlocked_val : k_patches[i].stock_val;
        if (k_patches[i].is_code && ctx && ctx->patch_u16) {
            ctx->patch_u16(k_patches[i].va, target);
        } else {
            *(volatile uint16_t *)k_patches[i].va = target;
            if (ctx && ctx->cache_flush)
                ctx->cache_flush((const void *)k_patches[i].va, 2u);
        }
        if (*(const volatile uint16_t *)k_patches[i].va != target) {
            feat_spec_unlock_inspect(&st);
            st.fail_addr = k_patches[i].va;
            st.fail_val = *(const volatile uint16_t *)k_patches[i].va;
            if (out_st) *out_st = st;
            return -2;
        }
    }
    __asm volatile("dsb sy" ::: "memory");
    feat_spec_unlock_inspect(&st);
    if (out_st) *out_st = st;
    return 0;
}

static void render_spec_ui(const spec_unlock_status_t *st, const luminol_cfg_t *cfg,
                           int sel, const char *msg)
{
    ui_draw_chrome(NULL, NULL, NULL);

    /* Info card (y=94..266) */
    ui_fill_rect(36u, 94u, 888u, 172u, COL_PANEL);
    ui_draw_border(36u, 94u, 888u, 172u, COL_BORDER);

    /* Status badge in top-right of card */
    uint32_t st_col = !st->supported ? COL_RED : (st->unlocked ? COL_GREEN : COL_SLATE);
    ui_fill_rect(728u, 108u, 178u, 38u, st_col);

    /* 3 Action rows (y=292 + i*66) */
    for (int i = 0; i < 3; i++) {
        uint32_t y = 292u + (uint32_t)i * 66u;
        ui_fill_rect(36u, y, 888u, 54u, (i == sel) ? COL_ROW_SEL : COL_PANEL);
        if (i == sel)
            ui_fill_rect(36u, y, 6u, 54u, COL_ACCENT);
        uint32_t bcol = COL_SLATE;
        if (i == 0) bcol = st->unlocked ? COL_AMBER : COL_GREEN;
        else if (i == 1) bcol = cfg->spec_unlock_enable ? COL_GREEN : COL_SLATE;
        else bcol = COL_ACCENT;
        ui_fill_rect(720u, y + 9u, 186u, 36u, bcol);
    }

    ui_fdl_frame_t fdl;
    if (ui_fdl_begin(&fdl)) {
        ui_fdl_text(32, 20, 32, COL_ACCENT, "\xE6\x8B\x8D\xE6\x91\x84\xE8\xA7\x84\xE6\xA0\xBC\xE8\xA7\xA3\xE9\x94\x81  Spec Unlocker");
        ui_fdl_text(746, 26, 22, COL_TXT_DIM, "MC801 V2.90 RAM");

        ui_fdl_text(54, 112, 24, COL_TXT_HI, "Open Gate 6K 3:2  (5952x3968  23.98p  10-bit HEVC MOV)");
        ui_fdl_text(54, 148, 24, COL_TXT_HI, "Wide 5.9K 16:9    (5888x3312  23.98p  10-bit HEVC MOV)");
        ui_fdl_text(54, 184, 22, COL_ACCENT, "Unlimited Recording Time in All Limited Modes (0x068261B6)");

        char line[96];
        char *p = str_append(line, line + sizeof(line), "Anchors: ");
        p = str_append_u32(p, line + sizeof(line), st->verified_anchors);
        p = str_append(p, line + sizeof(line), "/13   Active Patches: ");
        p = str_append_u32(p, line + sizeof(line), st->unlocked_words);
        p = str_append(p, line + sizeof(line), "/");
        p = str_append_u32(p, line + sizeof(line), st->total_patches);
        p = str_append(p, line + sizeof(line), st->live_mov_ok ? " (Live MOV)" : " (ROM+MOV; set MOV)");
        ui_fdl_text(54, 224, 20, st->supported ? COL_TXT_DIM : COL_RED, line);

        ui_fdl_text(744, 116, 22, COL_BG,
                    !st->supported ? "UNSUPPORTED" : (st->unlocked ? "UNLOCKED" : "STOCK"));

        /* Row labels */
        ui_fdl_text(58, 305, 25, (sel == 0) ? COL_TXT_HI : COL_TXT_DIM,
                    st->unlocked ? "\xE6\x81\xA2\xE5\xA4\x8D\xE5\x8E\x9F\xE5\x8E\x82\xE9\xBB\x98\xE8\xAE\xA4 / Restore Stock Limits"
                                 : "\xE7\xAB\x8B\xE5\x8D\xB3\xE8\xA7\xA3\xE9\x94\x81 6K & \xE4\xB8\x8D\xE9\x99\x90\xE6\x97\xB6 / Unlock Now");
        ui_fdl_text(740, 308, 22, COL_BG, st->unlocked ? "RESTORE" : "UNLOCK");

        ui_fdl_text(58, 371, 25, (sel == 1) ? COL_TXT_HI : COL_TXT_DIM,
                    "\xE5\xBC\x80\xE6\x9C\xBA\xE8\x87\xAA\xE5\x8A\xA8\xE8\xA7\xA3\xE9\x94\x81 / Auto-Unlock at Boot (eep_ow)");
        ui_fdl_text(740, 374, 22, COL_BG, cfg->spec_unlock_enable ? "ON" : "OFF");

        ui_fdl_text(58, 437, 25, (sel == 2) ? COL_TXT_HI : COL_TXT_DIM,
                    "\xE9\x87\x8D\xE6\x96\xB0\xE6\xA0\xA1\xE9\xAA\x8C\xE9\x94\x9A\xE7\x82\xB9 / Re-verify 13 Anchors");
        ui_fdl_text(740, 440, 22, COL_BG, "[CHECK]");

        if (msg && msg[0]) {
            ui_fdl_text(32, (int32_t)LCD_H - 38, 21, COL_ACCENT, msg);
        } else {
            ui_fdl_text(32, (int32_t)LCD_H - 38, 20, COL_TXT_DIM,
                        "UP/DN: Select   SET: Execute/Toggle   BACK: Return");
        }
    }
    ui_fdl_end_sync(&fdl, COL_PANEL);
}

int feat_spec_unlock_ui(const luminol_ctx_t *ctx, luminol_cfg_t *cfg)
{
    spec_unlock_status_t st;
    feat_spec_unlock_inspect(&st);
    int sel = 0;
    int changed = 0;
    const char *msg = st.supported
        ? "Select unlocked 6K/5.9K at bottom of Video -> Rec Quality (MOV)."
        : "Firmware anchor mismatch — write disabled for safety.";

    ui_wait_release(BTN_SET | BTN_RIGHT);
    uint32_t prev = ui_poll_buttons();
    render_spec_ui(&st, cfg, sel, msg);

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
            sel = (sel + 2) % 3;
        } else if (edge & BTN_DOWN) {
            sel = (sel + 1) % 3;
        } else if (edge & (BTN_SET | BTN_LEFT | BTN_RIGHT)) {
            if (sel == 0 && (edge & BTN_SET)) {
                int want = st.unlocked ? 0 : 1;
                int rc = feat_spec_unlock_apply(ctx, want, &st);
                if (rc == 0) {
                    cfg->spec_unlock_enable = (uint8_t)want;
                    changed = 1;
                    msg = want ? "Applied! OpenGate 6K/5.9K + Unlimited Rec active."
                               : "Restored all active patches to stock defaults.";
                } else {
                    msg = "Anchor mismatch or write verify failed — aborted safely.";
                }
            } else if (sel == 1) {
                cfg->spec_unlock_enable ^= 1u;
                changed = 1;
                msg = cfg->spec_unlock_enable ? "Auto-unlock enabled (Save to persist in eep_ow)."
                                              : "Auto-unlock disabled.";
            } else if (sel == 2 && (edge & BTN_SET)) {
                feat_spec_unlock_inspect(&st);
                msg = st.supported ? "All 13/13 MC801 V2.90 anchors verified OK."
                                   : "Anchor check failed!";
            }
        }
        render_spec_ui(&st, cfg, sel, msg);
    }
    ui_wait_release(BTN_BACK | BTN_SET);
    return changed;
}

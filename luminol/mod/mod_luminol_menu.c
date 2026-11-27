/* mod_luminol_menu.c — Luminol Control Center Menu + Official eep_ow Persistence.
 *
 * Hooks the official Main Menu entry "原神，启动!" (Online Manual @ 0x068A35A6,
 * inside Setup -> Other, right above Version Display) so clicking it opens the
 * native-resolution 960x640 Luminol Control Center instead of the QR code page.
 *
 * Settings persistence:
 *   - Stored in unused official eep_ow sector +0x1A000 (0x062BA000..0x062BA1FD,
 *     strictly preserving the +0x1FE sentinel magic 0xDF19).
 *   - Committed via official s5_eep_ow_commit_save() (VA 0x068324CB) — the exact
 *     same A/B ping-pong NAND persistence mechanism used by stock S5 settings!
 */
#include <stddef.h>
#include "luminol_api.h"
#include "luminol_cfg.h"
#include "luminol_font8x8.h"

/* Verified official firmware addresses (100% prog == ram) */
#define FN_ONLINE_MANUAL_ENTER  0x068A35A6u /* Hook target (Setup->Other->"原神，启动!") */
#define FN_EEP_OW_COMMIT_SAVE   0x068324CBu /* Thumb: official A/B eep_ow NAND commit */
#define FN_SLEEP_MS             0x066C23E9u /* Thumb: RTOS task sleep (ticks/ms) */
#define FN_UI_REPAINT           0x0683291Du /* Thumb: trigger DMP UI redraw */

/* Active DMP SMAPH-H double color buffers (uncached alias, 1024x768, top-down 960x640 viewport).
 * Real-S5-hardware-verified pixel format: 0xRRGGBBAA (LE bytes: [A, B, G, R]), A=0xFF opaque. */
#define DMP_FB0_BASE            0x8DA0A800u
#define DMP_FB1_BASE            0x8DD0A800u
#define DMP_FB_W                1024u
#define LCD_W                   960u
#define LCD_H                   640u

#define S5_RGBA(r, g, b, a) \
    (((uint32_t)(r) << 24) | ((uint32_t)(g) << 16) | ((uint32_t)(b) << 8) | (uint32_t)(a))
#define S5_RGB(r, g, b)         S5_RGBA((r), (g), (b), 0xFFu)

/* Hardware input registers & official key-poller RAM (verified on real S5 + QEMU) */
#define GPIO_POWER_SW           0x7F081000u /* u16 bit 4 active-low: 0=ON, 1=OFF */
#define GPIO_CENTER_SET         0x7F082814u /* u16 bit 4 active-low: MENU/SET */
#define GPIO_QMENU              0x7F08106Cu /* u16 bit 4 active-low: Q.MENU (failsafe exit) */
#define GPIO_SHUTTER_HALF       0x7F08103Cu /* u16 bit 4 active-high: SHUTTER_HALF / QEMU BACK */
#define KEY_POLLER_RAW0_VA      0x08E20F74u /* Official debounced raw0 bitmask (0x06544974) */
#define KEY_POLLER_RAW2_VA      0x08E20F7Cu /* Official debounced AF joystick bitmask */
#define ADC_RAM_B1C6_VA         0x08E21154u /* Official ADC Block 1 ch 6 (>=682: real S5 DELETE/BACK) */
#define ADC_BLK2_CH0            0x7F032014u /* Rear D-pad ADC fallback (QEMU) */

/* Sound table @ 0x06E35100 (28 entries x 16B: {ptr, size, ...}) */
#define SOUND_TABLE_VA          0x06E35100u

/* Key bitmask for menu polling */
#define BTN_UP                  (1u << 0)
#define BTN_DOWN                (1u << 1)
#define BTN_LEFT                (1u << 2)
#define BTN_RIGHT               (1u << 3)
#define BTN_SET                 (1u << 4)
#define BTN_BACK                (1u << 5)

typedef void (*void_fn)(void);
typedef void (*sleep_fn)(uint32_t ticks);

static const luminol_ctx_t *g_ctx;
static luminol_cfg_t        g_cfg;
static uint32_t             g_orig_beep_size[4];
static uint8_t              g_beep_saved;

/* ---- Utility helpers ---------------------------------------------------- */
static uint32_t cfg_crc32(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (uint32_t b = 0; b < 8u; b++) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

static void mem_copy(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0; i < n; i++)
        d[i] = s[i];
}

static void mem_zero(void *dst, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    for (uint32_t i = 0; i < n; i++)
        d[i] = 0;
}

/* ---- Official eep_ow persistence --------------------------------------- */
static void cfg_set_defaults(luminol_cfg_t *c)
{
    mem_zero(c, sizeof(*c));
    c->magic           = LUMINOL_CFG_MAGIC;
    c->version         = LUMINOL_CFG_VER;
    c->size            = sizeof(luminol_cfg_t);
    c->save_count      = 0u;
    c->focus_beep_mute = 0u;
    c->menu_theme      = 0u;
    c->boot_diag_badge = 1u;
    c->persist_mode    = 0u;
    c->demo_flag       = 0u;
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

static int cfg_save_to_eep(luminol_cfg_t *c, int commit_nand)
{
    /* Safety: verify official sector sentinel at +0x1FE is intact before saving */
    if (*(volatile uint16_t *)LUMINOL_EEP_SENTINEL_VA != LUMINOL_EEP_SENTINEL)
        return -1;

    c->magic   = LUMINOL_CFG_MAGIC;
    c->version = LUMINOL_CFG_VER;
    c->size    = sizeof(luminol_cfg_t);
    c->save_count++;
    c->crc32   = cfg_crc32(((const uint8_t *)c) + 16u, sizeof(*c) - 16u);

    /* Write strictly within 0x062BA000..0x062BA1FD (never touches +0x1FE) */
    mem_copy((void *)LUMINOL_EEP_SLOT_VA, c, sizeof(*c));

    if (commit_nand && c->persist_mode == 0u) {
        void_fn commit = (void_fn)FN_EEP_OW_COMMIT_SAVE;
        commit();
    }
    return 0;
}

/* ---- Live feature application ------------------------------------------ */
static void apply_settings(void)
{
    volatile uint32_t *snd = (volatile uint32_t *)SOUND_TABLE_VA;
    if (!g_beep_saved) {
        for (int i = 0; i < 4; i++)
            g_orig_beep_size[i] = snd[i * 4 + 1];
        g_beep_saved = 1u;
    }
    for (int i = 0; i < 4; i++) {
        snd[i * 4 + 1] = g_cfg.focus_beep_mute ? 0u : g_orig_beep_size[i];
    }

    if (g_ctx && g_ctx->diag) {
        g_ctx->diag->reserved[0] = 0x554E4D4Cu; /* "LMNU" */
        g_ctx->diag->reserved[1] = g_cfg.save_count;
        g_ctx->diag->reserved[2] =
            ((uint32_t)g_cfg.focus_beep_mute << 0) |
            ((uint32_t)g_cfg.menu_theme      << 8) |
            ((uint32_t)g_cfg.boot_diag_badge << 16) |
            ((uint32_t)g_cfg.persist_mode    << 24);
        g_ctx->diag->reserved[3] = g_cfg.demo_flag;
    }
}

/* ---- Direct 960x640 RGBA8888 (0xRRGGBBAA) top-down renderer (DMP FB0/FB1) */
static inline void put_px(uint32_t x, uint32_t y, uint32_t rgba)
{
    if (x >= LCD_W || y >= LCD_H)
        return;
    uint32_t off = y * DMP_FB_W + x;
    ((volatile uint32_t *)DMP_FB0_BASE)[off] = rgba;
    ((volatile uint32_t *)DMP_FB1_BASE)[off] = rgba;
}

static void fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgba)
{
    for (uint32_t dy = 0; dy < h; dy++) {
        uint32_t yy = y + dy;
        if (yy >= LCD_H)
            break;
        uint32_t row = yy * DMP_FB_W;
        volatile uint32_t *fb0 = (volatile uint32_t *)DMP_FB0_BASE + row;
        volatile uint32_t *fb1 = (volatile uint32_t *)DMP_FB1_BASE + row;
        uint32_t xend = (x + w > LCD_W) ? LCD_W : (x + w);
        for (uint32_t xx = x; xx < xend; xx++) {
            fb0[xx] = rgba;
            fb1[xx] = rgba;
        }
    }
}

static void draw_char(uint32_t x, uint32_t y, char ch, uint32_t fg, uint32_t scale)
{
    if (ch < 0x20 || ch > 0x7E)
        ch = '?';
    const uint8_t *glyph = LUMINOL_FONT8X8[(uint8_t)ch - 0x20u];
    for (uint32_t row = 0; row < 8u; row++) {
        uint8_t bits = glyph[row];
        if (!bits)
            continue;
        for (uint32_t col = 0; col < 8u; col++) {
            if (bits & (0x80u >> col)) {
                for (uint32_t sy = 0; sy < scale; sy++) {
                    for (uint32_t sx = 0; sx < scale; sx++) {
                        put_px(x + col * scale + sx, y + row * scale + sy, fg);
                    }
                }
            }
        }
    }
}

static void draw_str(uint32_t x, uint32_t y, const char *s, uint32_t fg, uint32_t scale)
{
    while (*s) {
        draw_char(x, y, *s++, fg, scale);
        x += 8u * scale;
    }
}

static void u32_to_dec(uint32_t v, char *buf)
{
    char tmp[12];
    int n = 0;
    if (v == 0u) {
        buf[0] = '0';
        buf[1] = '\0';
        return;
    }
    while (v > 0u && n < 10) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    for (int i = 0; i < n; i++)
        buf[i] = tmp[n - 1 - i];
    buf[n] = '\0';
}

/* ---- Hardware button polling (official key poller + direct fallback) --- */
static int power_switch_is_off(void)
{
    return (*(volatile uint16_t *)GPIO_POWER_SW & 0x10u) != 0u;
}

static uint32_t poll_buttons(void)
{
    uint32_t b = 0u;
    uint32_t raw0 = *(volatile uint32_t *)KEY_POLLER_RAW0_VA;
    uint32_t raw2 = *(volatile uint32_t *)KEY_POLLER_RAW2_VA;

    /* Rear D-pad & AF joystick from official calibrated key poller (0x06544974) */
    if ((raw0 & 0x00000004u) || (raw2 & 0x00000004u)) b |= BTN_UP;
    if ((raw0 & 0x00000008u) || (raw2 & 0x00000008u)) b |= BTN_DOWN;
    if ((raw0 & 0x00000010u) || (raw2 & 0x00000010u)) b |= BTN_RIGHT;
    if ((raw0 & 0x00000020u) || (raw2 & 0x00000020u)) b |= BTN_LEFT;

    /* MENU/SET */
    if ((raw0 & 0x00008000u) || ((*(volatile uint16_t *)GPIO_CENTER_SET & 0x10u) == 0u))
        b |= BTN_SET;

    /* BACK / EXIT: real S5 DELETE/BACK (raw0 0x10000 / ADC B1C6 >= 682),
     * Q.MENU (failsafe), or SHUTTER_HALF (stock exit & QEMU backspace). */
    if ((raw0 & 0x00010801u) ||
        (*(volatile uint16_t *)ADC_RAM_B1C6_VA >= 682u) ||
        ((*(volatile uint16_t *)GPIO_QMENU & 0x10u) == 0u) ||
        ((*(volatile uint16_t *)GPIO_SHUTTER_HALF & 0x10u) != 0u)) {
        b |= BTN_BACK;
    }

    /* Direct ADC Block 2 ch 0 fallback (for fast single-frame edge response in QEMU) */
    if ((b & (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)) == 0u) {
        uint32_t adc = *(volatile uint32_t *)ADC_BLK2_CH0 & 0x3FFu;
        if (adc < 90u)
            b |= BTN_LEFT;
        else if (adc < 285u)
            b |= BTN_UP;
        else if (adc < 495u)
            b |= BTN_RIGHT;
        else if (adc < 750u)
            b |= BTN_DOWN;
    }
    return b;
}

/* ---- Menu rendering ---------------------------------------------------- */
#define MENU_ITEM_COUNT 7

static void render_menu(int sel, int dirty, const char *status_msg)
{
    uint32_t accent = S5_RGB(0x38, 0xBD, 0xF8); /* Luminol Cyan */
    if (g_cfg.menu_theme == 1u)
        accent = S5_RGB(0xF5, 0x9E, 0x0B);      /* Amber */
    else if (g_cfg.menu_theme == 2u)
        accent = S5_RGB(0x34, 0xD3, 0x99);      /* Emerald */

    const uint32_t bg        = S5_RGB(0x0F, 0x17, 0x2A);
    const uint32_t panel     = S5_RGB(0x1E, 0x29, 0x3B);
    const uint32_t row_sel   = S5_RGB(0x28, 0x37, 0x4F);
    const uint32_t txt_hi    = S5_RGB(0xF8, 0xFA, 0xFC);
    const uint32_t txt_dim   = S5_RGB(0x94, 0xA3, 0xB8);
    const uint32_t badge_on  = S5_RGB(0x10, 0xB9, 0x81);
    const uint32_t badge_off = S5_RGB(0x47, 0x55, 0x69);

    /* Background & top header */
    fill_rect(0, 0, LCD_W, LCD_H, bg);
    fill_rect(0, 0, LCD_W, 74, panel);
    fill_rect(0, 74, LCD_W, 4, accent);

    draw_str(32, 18, "LUMINOL CONTROL CENTER", accent, 3);
    draw_str(690, 28, "S5 v2.0", txt_hi, 2);

    /* Left sidebar tab indicator (highlights Luminol tab) */
    fill_rect(0, 78, 96, LCD_H - 134, S5_RGB(0x14, 0x1E, 0x30));
    fill_rect(0, 108, 6, 72, accent);
    fill_rect(6, 108, 90, 72, row_sel);
    draw_str(22, 128, "LMN", accent, 2);
    draw_str(18, 152, "MENU", txt_hi, 2);

    /* Right status bar (save count + dirty indicator) */
    char num[12];
    u32_to_dec(g_cfg.save_count, num);
    draw_str(124, 92, "eep_ow SAVES:", txt_dim, 2);
    draw_str(344, 92, num, accent, 2);
    draw_str(440, 92, dirty ? "[UNSAVED]" : "[SYNCED]",
             dirty ? S5_RGB(0xF5, 0x9E, 0x0B) : badge_on, 2);

    static const char *const labels[MENU_ITEM_COUNT] = {
        "Focus Beep Mute",
        "Menu Accent Theme",
        "Boot Diag Status",
        "Persistence Backend",
        "Demo Feature Flag",
        "Reset Defaults",
        "Save to eep_ow & Exit",
    };
    static const char *const themes[3] = { "CYAN", "AMBER", "EMERALD" };

    for (int i = 0; i < MENU_ITEM_COUNT; i++) {
        uint32_t y = 132u + (uint32_t)i * 62u;
        uint32_t row_bg = (i == sel) ? row_sel : panel;
        fill_rect(116, y, 816, 52, row_bg);
        if (i == sel)
            fill_rect(116, y, 6, 52, accent);

        draw_str(136, y + 18, labels[i], (i == sel) ? txt_hi : txt_dim, 2);

        const char *val = NULL;
        uint32_t vcol = badge_off;
        if (i == 0) {
            val = g_cfg.focus_beep_mute ? "ON" : "OFF";
            vcol = g_cfg.focus_beep_mute ? badge_on : badge_off;
        } else if (i == 1) {
            val = themes[g_cfg.menu_theme % 3u];
            vcol = accent;
        } else if (i == 2) {
            val = g_cfg.boot_diag_badge ? "ON" : "OFF";
            vcol = g_cfg.boot_diag_badge ? badge_on : badge_off;
        } else if (i == 3) {
            val = (g_cfg.persist_mode == 0u) ? "EEP_OW A/B" : "RAM ONLY";
            vcol = (g_cfg.persist_mode == 0u) ? badge_on : S5_RGB(0xF5, 0x9E, 0x0B);
        } else if (i == 4) {
            val = g_cfg.demo_flag ? "ON" : "OFF";
            vcol = g_cfg.demo_flag ? badge_on : badge_off;
        } else if (i == 5) {
            val = "[SET]";
            vcol = S5_RGB(0xEF, 0x44, 0x44);
        } else if (i == 6) {
            val = "[ENTER]";
            vcol = accent;
        }
        if (val) {
            fill_rect(736, y + 10, 180, 32, vcol);
            draw_str(748, y + 18, val, S5_RGB(0x0F, 0x17, 0x2A), 2);
        }
    }

    /* Footer bar */
    fill_rect(0, LCD_H - 56, LCD_W, 56, panel);
    fill_rect(0, LCD_H - 56, LCD_W, 2, S5_RGB(0x33, 0x41, 0x55));
    if (status_msg && status_msg[0]) {
        draw_str(32, LCD_H - 38, status_msg, accent, 2);
    } else {
        draw_str(32, LCD_H - 38, "UP/DN:Select  L/R/SET:Toggle  BACK/Q:Exit", txt_dim, 2);
    }
    __asm volatile("dsb sy" ::: "memory");
}

/* ---- Hook target replacing OnlineManual_Enter (0x068A35A6) ------------- */
static void luminol_menu_enter(int sel_arg __attribute__((unused)),
                               int flag_arg __attribute__((unused)))
{
    if (g_ctx && g_ctx->diag)
        g_ctx->diag->reserved[4]++;
    sleep_fn sleep_ms = (sleep_fn)FN_SLEEP_MS;
    int sel = 0;
    int dirty = 0;
    const char *msg = NULL;

    /* Wait until user releases the MENU/SET press that entered this page (1 tick ≈ 10ms) */
    for (int i = 0; i < 100 && (poll_buttons() & BTN_SET); i++)
        sleep_ms(2);

    uint32_t prev = poll_buttons();
    render_menu(sel, dirty, msg);

    for (;;) {
        if (power_switch_is_off())
            break;
        sleep_ms(2);
        if (power_switch_is_off())
            break;
        uint32_t now = poll_buttons();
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
                apply_settings();
            } else if (sel == 1) {
                int dir = (edge & BTN_LEFT) ? 2 : 1;
                g_cfg.menu_theme = (uint8_t)((g_cfg.menu_theme + dir) % 3);
                dirty = 1;
                apply_settings();
            } else if (sel == 2) {
                g_cfg.boot_diag_badge ^= 1u;
                dirty = 1;
                apply_settings();
            } else if (sel == 3) {
                g_cfg.persist_mode ^= 1u;
                dirty = 1;
                apply_settings();
            } else if (sel == 4) {
                g_cfg.demo_flag ^= 1u;
                dirty = 1;
                apply_settings();
            } else if (sel == 5 && (edge & BTN_SET)) {
                uint32_t old_saves = g_cfg.save_count;
                cfg_set_defaults(&g_cfg);
                g_cfg.save_count = old_saves;
                dirty = 1;
                apply_settings();
                msg = "Defaults restored (press Save & Exit to commit)";
            } else if (sel == 6 && (edge & BTN_SET)) {
                render_menu(sel, dirty, "Saving to official eep_ow A/B NAND...");
                int rc = cfg_save_to_eep(&g_cfg, 1);
                dirty = 0;
                apply_settings();
                render_menu(sel, dirty, rc == 0 ? "Saved to eep_ow! Returning..." : "eep_ow sentinel error!");
                sleep_ms(30);
                break;
            }
        } else if (edge & BTN_BACK) {
            if (dirty) {
                render_menu(sel, dirty, "Auto-saving to official eep_ow...");
                cfg_save_to_eep(&g_cfg, 1);
                apply_settings();
            }
            break;
        }

        render_menu(sel, dirty, msg);
    }

    /* Wait for BACK/SET release so stock menu doesn't also consume the press */
    for (int i = 0; i < 100 && (poll_buttons() & (BTN_BACK | BTN_SET)); i++)
        sleep_ms(2);

    /* Trigger stock UI repaint to cleanly restore Setup -> Other menu */
    void_fn repaint = (void_fn)FN_UI_REPAINT;
    repaint();
}

/* ---- Module Entry Point ------------------------------------------------ */
__attribute__((section(".text.entry")))
int luminol_main(const luminol_ctx_t *ctx)
{
    if (!ctx || ctx->api_ver != LUMINOL_API_VER)
        return -1;
    g_ctx = ctx;

    /* 1. Load persistent settings from official eep_ow sector +0x1A000 */
    int loaded = cfg_load_from_eep(&g_cfg);
    if (!loaded)
        cfg_set_defaults(&g_cfg);

    /* 2. Apply active settings right at boot */
    apply_settings();

    /* 3. Hook Setup -> Other -> "原神，启动!" (OnlineManual_Enter @ 0x068A35A6) */
    if (ctx->hook_thumb_ldr) {
        ctx->hook_thumb_ldr(FN_ONLINE_MANUAL_ENTER, (uint32_t)luminol_menu_enter);
    }

    if (ctx->diag) {
        ctx->diag->reserved[4] = (uint32_t)loaded;
        ctx->diag->reserved[5] = FN_ONLINE_MANUAL_ENTER;
    }
    return 0x20261127;
}

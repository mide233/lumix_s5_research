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

/* Verified official firmware addresses (100% prog == ram) */
#define FN_ONLINE_MANUAL_ENTER  0x068A35A6u /* Hook target (Setup->Other->"原神，启动!") */
#define FN_EEP_OW_COMMIT_SAVE   0x068324CBu /* Thumb: official A/B eep_ow NAND commit */
#define FN_SLEEP_MS             0x066C23E9u /* Thumb: RTOS task sleep (ticks/ms) */
#define FN_UI_REPAINT           0x0683291Du /* Thumb: trigger DMP UI redraw */

/* Verified official OpenVG 1.1 & FDL vector font APIs (program + postboot1 V2.90) */
#define FN_EGL_GET_CURR         0x065DAAB5u /* Thumb: active global EGL ctx+surface */
#define FN_VG_FINISH            0x065D92CBu /* Thumb: vgFinish() */
#define FN_VG_LOAD_IDENTITY     0x065D92F3u /* Thumb: vgLoadIdentity() */
#define FN_VG_LOAD_MATRIX       0x065D9307u /* Thumb: vgLoadMatrix(const float *m) */
#define FN_VG_GET_MATRIX        0x065D931Fu /* Thumb: vgGetMatrix(float *m) */
#define FN_VG_TRANSLATE         0x065D934Fu /* Thumb: vgTranslate(f32 tx, f32 ty) */
#define FN_VG_SCALE             0x065D936Bu /* Thumb: vgScale(f32 sx, f32 sy) */
#define FN_VG_SETI              0x065D93D7u /* Thumb: vgSeti(param, val) */
#define FN_VG_GETI              0x065D9451u /* Thumb: vgGeti(param) */
#define FN_TEXT_CREATE_PATH     0x072A09B7u /* Thumb: VGPath (const u8 *desc, const char *utf8) */
#define FN_TEXT_RELEASE_PATH    0x072A09BFu /* Thumb: void (VGPath) */
#define FN_TEXT_DRAW_PATH       0x072A09F1u /* Thumb: int (const u8 *desc, VGPath, u32 rgba) */

#define VG_MATRIX_MODE          0x1100u
#define VG_BLEND_MODE           0x1101u
#define VG_FILL_RULE            0x1104u
#define VG_RENDERING_QUALITY    0x1112u
#define VG_SCISSORING           0x1131u
#define VG_MATRIX_PATH_USER     0x1400u

#define FDL_CTX_PTR_VA          0x0B14BF4Cu /* Global FDL vector font engine context pointer */

/* Active DMP SMAPH-H double color buffers (uncached alias, 1024x768, top-down 960x640 viewport).
 * Real-S5-hardware-verified pixel format: 0xRRGGBBAA (LE bytes: [A, B, G, R]), A=0xFF opaque. */
#define DMP_FB0_BASE            0x8DA0A800u
#define DMP_FB1_BASE            0x8DD0A800u
#define DMP_FB_W                1024u
#define DMP_FB_H                768u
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
typedef void *(*egl_curr_fn)(void);
typedef uint32_t (*vg_get_fn)(uint32_t);
typedef void (*vg_seti_fn)(uint32_t, uint32_t);
typedef void (*vg_mat_fn)(float *);
typedef void (*vg_f2_fn)(uint32_t, uint32_t);
typedef uint32_t (*text_create_fn)(const uint8_t *desc, const char *utf8);
typedef void (*text_release_fn)(uint32_t path);
typedef int (*text_draw_fn)(const uint8_t *desc, uint32_t path, uint32_t rgba);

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

/* ---- Direct 960x640 RGBA8888 (0xRRGGBBAA) top-down renderer + FDL font -- */
static uint32_t i32_to_f32_bits(int32_t v)
{
    if (v == 0)
        return 0u;
    uint32_t sign = (v < 0) ? 0x80000000u : 0u;
    uint32_t mag = (v < 0) ? (uint32_t)(-v) : (uint32_t)v;
    int msb = 31 - __builtin_clz(mag);
    uint32_t exp = (uint32_t)(127 + msb);
    uint32_t mant = (msb <= 23) ? (mag << (23 - msb)) : (mag >> (msb - 23));
    return sign | (exp << 23) | (mant & 0x7FFFFFu);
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

static void copy_fb(uint32_t dst_base, uint32_t src_base)
{
    for (uint32_t y = 0; y < LCD_H; y++) {
        uint32_t row = y * DMP_FB_W;
        volatile uint32_t *dst = (volatile uint32_t *)dst_base + row;
        const volatile uint32_t *src = (const volatile uint32_t *)src_base + row;
        for (uint32_t x = 0; x < LCD_W; x++)
            dst[x] = src[x];
    }
}

static void draw_fdl_str(int32_t x, int32_t screen_y, uint8_t size_px, uint32_t rgba, const char *utf8)
{
    if (!utf8 || !utf8[0])
        return;
    void_fn vgLoadIdentity = (void_fn)FN_VG_LOAD_IDENTITY;
    vg_f2_fn vgTranslate = (vg_f2_fn)FN_VG_TRANSLATE;
    vg_f2_fn vgScale = (vg_f2_fn)FN_VG_SCALE;
    text_create_fn text_create = (text_create_fn)FN_TEXT_CREATE_PATH;
    text_release_fn text_release = (text_release_fn)FN_TEXT_RELEASE_PATH;
    text_draw_fn text_draw = (text_draw_fn)FN_TEXT_DRAW_PATH;

    uint8_t desc[12] = { size_px, size_px, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    uint32_t path = text_create(desc, utf8);
    if (!path)
        return;
    vgLoadIdentity();
    vgTranslate(i32_to_f32_bits(x), i32_to_f32_bits((int32_t)DMP_FB_H - screen_y));
    vgScale(0x3F800000u, 0xBF800000u); /* (1.0f, -1.0f) for top-down screen glyphs */
    text_draw(desc, path, rgba);
    text_release(path);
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
#define MENU_ITEM_COUNT 6

static void render_menu(int sel, int dirty, const char *status_msg)
{
    const uint32_t accent    = S5_RGB(0x38, 0xBD, 0xF8); /* Fixed Luminol Cyan */
    const uint32_t bg        = S5_RGB(0x0F, 0x17, 0x2A);
    const uint32_t panel     = S5_RGB(0x1E, 0x29, 0x3B);
    const uint32_t row_sel   = S5_RGB(0x28, 0x37, 0x4F);
    const uint32_t txt_hi    = S5_RGB(0xF8, 0xFA, 0xFC);
    const uint32_t txt_dim   = S5_RGB(0x94, 0xA3, 0xB8);
    const uint32_t badge_on  = S5_RGB(0x10, 0xB9, 0x81);
    const uint32_t badge_off = S5_RGB(0x47, 0x55, 0x69);

    /* Background & top header (CPU fills both FB0/FB1 before DMP draws vector text) */
    fill_rect(0, 0, LCD_W, LCD_H, bg);
    fill_rect(0, 0, LCD_W, 74, panel);
    fill_rect(0, 74, LCD_W, 4, accent);

    /* Left sidebar tab indicator (highlights Luminol tab) */
    fill_rect(0, 78, 96, LCD_H - 134, S5_RGB(0x14, 0x1E, 0x30));
    fill_rect(0, 108, 6, 72, accent);
    fill_rect(6, 108, 90, 72, row_sel);

    static const char *const labels[MENU_ITEM_COUNT] = {
        "Focus Beep Mute",
        "Boot Diag Status",
        "Persistence Backend",
        "Demo Feature Flag",
        "Reset Defaults",
        "Save to eep_ow & Exit",
    };

    const char *vals[MENU_ITEM_COUNT];
    for (int i = 0; i < MENU_ITEM_COUNT; i++) {
        uint32_t y = 132u + (uint32_t)i * 62u;
        uint32_t row_bg = (i == sel) ? row_sel : panel;
        fill_rect(116, y, 816, 52, row_bg);
        if (i == sel)
            fill_rect(116, y, 6, 52, accent);

        const char *val = NULL;
        uint32_t vcol = badge_off;
        if (i == 0) {
            val = g_cfg.focus_beep_mute ? "ON" : "OFF";
            vcol = g_cfg.focus_beep_mute ? badge_on : badge_off;
        } else if (i == 1) {
            val = g_cfg.boot_diag_badge ? "ON" : "OFF";
            vcol = g_cfg.boot_diag_badge ? badge_on : badge_off;
        } else if (i == 2) {
            val = (g_cfg.persist_mode == 0u) ? "EEP_OW A/B" : "RAM ONLY";
            vcol = (g_cfg.persist_mode == 0u) ? badge_on : S5_RGB(0xF5, 0x9E, 0x0B);
        } else if (i == 3) {
            val = g_cfg.demo_flag ? "ON" : "OFF";
            vcol = g_cfg.demo_flag ? badge_on : badge_off;
        } else if (i == 4) {
            val = "[SET]";
            vcol = S5_RGB(0xEF, 0x44, 0x44);
        } else if (i == 5) {
            val = "[ENTER]";
            vcol = accent;
        }
        vals[i] = val;
        if (val)
            fill_rect(736, y + 8, 180, 36, vcol);
    }

    /* Footer bar */
    fill_rect(0, LCD_H - 56, LCD_W, 56, panel);
    fill_rect(0, LCD_H - 56, LCD_W, 2, S5_RGB(0x33, 0x41, 0x55));
    __asm volatile("dsb sy" ::: "memory");

    /* Render all text with Panasonic's official FDL vector font via OpenVG/DMP */
    egl_curr_fn egl_curr = (egl_curr_fn)FN_EGL_GET_CURR;
    if (*(void *volatile *)FDL_CTX_PTR_VA && egl_curr()) {
        vg_get_fn vgGeti = (vg_get_fn)FN_VG_GETI;
        vg_seti_fn vgSeti = (vg_seti_fn)FN_VG_SETI;
        vg_mat_fn vgGetMatrix = (vg_mat_fn)FN_VG_GET_MATRIX;
        vg_mat_fn vgLoadMatrix = (vg_mat_fn)FN_VG_LOAD_MATRIX;
        void_fn vgFinish = (void_fn)FN_VG_FINISH;

        uint32_t saved_mm = vgGeti(VG_MATRIX_MODE);
        uint32_t saved_sciss = vgGeti(VG_SCISSORING);
        uint32_t saved_blend = vgGeti(VG_BLEND_MODE);
        uint32_t saved_fill = vgGeti(VG_FILL_RULE);
        uint32_t saved_qual = vgGeti(VG_RENDERING_QUALITY);
        float saved_mat[9];
        vgSeti(VG_MATRIX_MODE, VG_MATRIX_PATH_USER);
        vgGetMatrix(saved_mat);
        vgSeti(VG_SCISSORING, 0u);

        draw_fdl_str(32, 20, 34, accent, "LUMINOL CONTROL CENTER");
        draw_fdl_str(816, 25, 24, txt_hi, "S5 v2.0");

        draw_fdl_str(30, 118, 22, accent, "LMN");
        draw_fdl_str(26, 148, 20, txt_hi, "MENU");

        char num[12];
        u32_to_dec(g_cfg.save_count, num);
        draw_fdl_str(124, 92, 22, txt_dim, "eep_ow SAVES:");
        draw_fdl_str(292, 92, 22, accent, num);
        draw_fdl_str(356, 92, 22,
                     dirty ? S5_RGB(0xF5, 0x9E, 0x0B) : badge_on,
                     dirty ? "[UNSAVED]" : "[SYNCED]");

        for (int i = 0; i < MENU_ITEM_COUNT; i++) {
            int32_t y = 132 + i * 62;
            draw_fdl_str(138, y + 11, 26, (i == sel) ? txt_hi : txt_dim, labels[i]);
            if (vals[i])
                draw_fdl_str(752, y + 15, 22, S5_RGB(0x0F, 0x17, 0x2A), vals[i]);
        }

        if (status_msg && status_msg[0]) {
            draw_fdl_str(32, (int32_t)LCD_H - 38, 22, accent, status_msg);
        } else {
            draw_fdl_str(32, (int32_t)LCD_H - 38, 22, txt_dim,
                         "UP/DN: Select   L/R/SET: Toggle   BACK/Q: Exit");
        }

        vgFinish();

        vgLoadMatrix(saved_mat);
        vgSeti(VG_SCISSORING, saved_sciss);
        vgSeti(VG_BLEND_MODE, saved_blend);
        vgSeti(VG_FILL_RULE, saved_fill);
        vgSeti(VG_RENDERING_QUALITY, saved_qual);
        vgSeti(VG_MATRIX_MODE, saved_mm);

        /* Detect which double buffer DMP actually rasterized into and mirror it to the peer */
        int fb0_drawn = 0, fb1_drawn = 0;
        for (uint32_t y = 20u; y < 56u && !fb0_drawn && !fb1_drawn; y += 2u) {
            const volatile uint32_t *p0 = (const volatile uint32_t *)DMP_FB0_BASE + y * DMP_FB_W;
            const volatile uint32_t *p1 = (const volatile uint32_t *)DMP_FB1_BASE + y * DMP_FB_W;
            for (uint32_t x = 32u; x < 260u; x += 2u) {
                if (p0[x] != panel) { fb0_drawn = 1; break; }
                if (p1[x] != panel) { fb1_drawn = 1; break; }
            }
        }
        if (fb0_drawn)
            copy_fb(DMP_FB1_BASE, DMP_FB0_BASE);
        else if (fb1_drawn)
            copy_fb(DMP_FB0_BASE, DMP_FB1_BASE);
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
                g_cfg.boot_diag_badge ^= 1u;
                dirty = 1;
                apply_settings();
            } else if (sel == 2) {
                g_cfg.persist_mode ^= 1u;
                dirty = 1;
                apply_settings();
            } else if (sel == 3) {
                g_cfg.demo_flag ^= 1u;
                dirty = 1;
                apply_settings();
            } else if (sel == 4 && (edge & BTN_SET)) {
                uint32_t old_saves = g_cfg.save_count;
                cfg_set_defaults(&g_cfg);
                g_cfg.save_count = old_saves;
                dirty = 1;
                apply_settings();
                msg = "Defaults restored (press Save & Exit to commit)";
            } else if (sel == 5 && (edge & BTN_SET)) {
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

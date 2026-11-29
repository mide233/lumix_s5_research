/* ui_gfx.c — DMP 960x640 primitives, official FDL vector font, input & VFS helpers. */
#include <stddef.h>
#include "ui_gfx.h"

/* Hardware input registers & official key-poller RAM (verified on real S5 + QEMU) */
#define GPIO_POWER_SW           0x7F081000u /* u16 bit 4 active-low: 0=ON, 1=OFF */
#define GPIO_CENTER_SET         0x7F082814u /* u16 bit 4 active-low: MENU/SET */
#define GPIO_QMENU              0x7F08106Cu /* u16 bit 4 active-low: Q.MENU (failsafe exit) */
#define GPIO_SHUTTER_HALF       0x7F08103Cu /* u16 bit 4 active-high: SHUTTER_HALF / QEMU BACK */
#define KEY_POLLER_RAW0_VA      0x08E20F74u /* Official debounced raw0 bitmask (0x06544974) */
#define KEY_POLLER_RAW2_VA      0x08E20F7Cu /* Official debounced AF joystick bitmask */
#define ADC_RAM_B1C6_VA         0x08E21154u /* Official ADC Block 1 ch 6 (>=682: real S5 BACK) */
#define ADC_BLK2_CH0            0x7F032014u /* Rear D-pad ADC fallback (QEMU) */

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

void *memset(void *s, int c, size_t n)
{
    uint8_t *p = (uint8_t *)s;
    for (size_t i = 0; i < n; i++)
        p[i] = (uint8_t)c;
    return s;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++)
        d[i] = s[i];
    return dst;
}

void mem_copy(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0; i < n; i++)
        d[i] = s[i];
}

void mem_zero(void *dst, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    for (uint32_t i = 0; i < n; i++)
        d[i] = 0u;
}

/* ---- Fixed scratch reservation registry (single source of truth) -------- */
/* These ranges are always reserved, even while a feature is disabled: the SFX
 * first-fit allocator must never hand them out, and MemDiag renders them as
 * Luminol system memory. Physical addresses only (see ui_gfx.h). */
static const lmn_region_t k_lmn_regions[] = {
    { 0x8F0C0000u, 0x8F0D0000u }, /* LUT work table (feat_lut.c g_lut_work) */
    { 0x8F0D0000u, 0x8F0E0000u }, /* LUT slot snapshots (feat_lut.c g_slot_snap) */
    { 0x8F1E0000u, 0x8F1F0000u }, /* silent PCM for Focus Beep Mute (feat_sfx.c) */
    { LMN_STACK_PHYS_START, LMN_STACK_PHYS_END },
    { LMN_DIAG_PHYS_START, LMN_DIAG_PHYS_END },
    { LMN_BG_PHYS_START, LMN_BG_PHYS_END },
};

const lmn_region_t *lmn_regions(uint32_t *count)
{
    if (count)
        *count = (uint32_t)(sizeof(k_lmn_regions) / sizeof(k_lmn_regions[0]));
    return k_lmn_regions;
}

int lmn_region_overlaps(uint32_t phys_start, uint32_t phys_end)
{
    if (phys_end <= phys_start)
        return 0;
    for (uint32_t i = 0u; i < sizeof(k_lmn_regions) / sizeof(k_lmn_regions[0]); i++) {
        if (phys_start < k_lmn_regions[i].end && k_lmn_regions[i].start < phys_end)
            return 1;
    }
    return 0;
}

void u32_to_dec(uint32_t v, char *buf)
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

void u32_to_hex8(uint32_t v, char *buf)
{
    static const char hex[16] = "0123456789ABCDEF";
    buf[0] = '0';
    buf[1] = 'x';
    for (int i = 0; i < 8; i++)
        buf[2 + i] = hex[(v >> (28 - i * 4)) & 0xFu];
    buf[10] = '\0';
}

char *str_append(char *dst, char *end, const char *s)
{
    if (!dst || !end || dst >= end)
        return dst;
    while (*s && dst + 1 < end)
        *dst++ = *s++;
    *dst = '\0';
    return dst;
}

char *str_append_u32(char *dst, char *end, uint32_t v)
{
    char tmp[16];
    u32_to_dec(v, tmp);
    return str_append(dst, end, tmp);
}

char *str_append_hex8(char *dst, char *end, uint32_t v)
{
    char tmp[12];
    u32_to_hex8(v, tmp);
    return str_append(dst, end, tmp);
}

uint32_t i32_to_f32_bits(int32_t v)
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

void ui_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgba)
{
    if (x >= LCD_W || y >= LCD_H || w == 0u || h == 0u)
        return;
    uint32_t xend = (x + w > LCD_W) ? LCD_W : (x + w);
    uint32_t yend = (y + h > LCD_H) ? LCD_H : (y + h);
    for (uint32_t yy = y; yy < yend; yy++) {
        uint32_t row = yy * DMP_FB_W;
        volatile uint32_t *fb0 = (volatile uint32_t *)DMP_FB0_BASE + row;
        volatile uint32_t *fb1 = (volatile uint32_t *)DMP_FB1_BASE + row;
        for (uint32_t xx = x; xx < xend; xx++) {
            fb0[xx] = rgba;
            fb1[xx] = rgba;
        }
    }
}

void ui_draw_border(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgba)
{
    if (w < 2u || h < 2u)
        return;
    ui_fill_rect(x, y, w, 1u, rgba);
    ui_fill_rect(x, y + h - 1u, w, 1u, rgba);
    ui_fill_rect(x, y, 1u, h, rgba);
    ui_fill_rect(x + w - 1u, y, 1u, h, rgba);
}

void ui_copy_fb(uint32_t dst_base, uint32_t src_base)
{
    for (uint32_t y = 0u; y < LCD_H; y++) {
        uint32_t row = y * DMP_FB_W;
        volatile uint32_t *dst = (volatile uint32_t *)dst_base + row;
        const volatile uint32_t *src = (const volatile uint32_t *)src_base + row;
        for (uint32_t x = 0u; x < LCD_W; x++)
            dst[x] = src[x];
    }
}

int ui_fdl_begin(ui_fdl_frame_t *st)
{
    __asm volatile("dsb sy" ::: "memory");
    st->active = 0u;
    egl_curr_fn egl_curr = (egl_curr_fn)FN_EGL_GET_CURR;
    if (!*(void *volatile *)FDL_CTX_PTR_VA || !egl_curr())
        return 0;

    vg_get_fn vgGeti = (vg_get_fn)FN_VG_GETI;
    vg_seti_fn vgSeti = (vg_seti_fn)FN_VG_SETI;
    vg_mat_fn vgGetMatrix = (vg_mat_fn)FN_VG_GET_MATRIX;

    st->saved_mm    = vgGeti(VG_MATRIX_MODE);
    st->saved_sciss = vgGeti(VG_SCISSORING);
    st->saved_blend = vgGeti(VG_BLEND_MODE);
    st->saved_fill  = vgGeti(VG_FILL_RULE);
    st->saved_qual  = vgGeti(VG_RENDERING_QUALITY);
    vgSeti(VG_MATRIX_MODE, VG_MATRIX_PATH_USER);
    vgGetMatrix(st->saved_mat);
    vgSeti(VG_SCISSORING, 0u);
    st->active = 1u;
    return 1;
}

void ui_fdl_text(int32_t x, int32_t screen_y, uint8_t size_px, uint32_t rgba, const char *utf8)
{
    if (!utf8 || !utf8[0])
        return;
    void_fn vgLoadIdentity = (void_fn)FN_VG_LOAD_IDENTITY;
    void_fn vgFinish = (void_fn)FN_VG_FINISH;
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
    vgScale(0x3F800000u, 0xBF800000u);
    text_draw(desc, path, rgba);
    if (size_px >= 28u)
        vgFinish();
    text_release(path);
}

static int g_drawn_fb = -1;

int ui_last_drawn_fb(void)
{
    return g_drawn_fb;
}

static void fdl_restore_state(const ui_fdl_frame_t *st)
{
    vg_seti_fn vgSeti = (vg_seti_fn)FN_VG_SETI;
    vg_mat_fn vgLoadMatrix = (vg_mat_fn)FN_VG_LOAD_MATRIX;
    void_fn vgFinish = (void_fn)FN_VG_FINISH;

    vgFinish();

    vgLoadMatrix((float *)st->saved_mat);
    vgSeti(VG_SCISSORING, st->saved_sciss);
    vgSeti(VG_BLEND_MODE, st->saved_blend);
    vgSeti(VG_FILL_RULE, st->saved_fill);
    vgSeti(VG_RENDERING_QUALITY, st->saved_qual);
    vgSeti(VG_MATRIX_MODE, st->saved_mm);
}

void ui_fdl_end_sync(const ui_fdl_frame_t *st, uint32_t header_bg_rgba)
{
    if (!st->active) {
        __asm volatile("dsb sy" ::: "memory");
        return;
    }

    fdl_restore_state(st);

    int fb0_drawn = 0, fb1_drawn = 0;
    for (uint32_t y = 16u; y < 60u && !fb0_drawn && !fb1_drawn; y += 2u) {
        const volatile uint32_t *p0 = (const volatile uint32_t *)DMP_FB0_BASE + y * DMP_FB_W;
        const volatile uint32_t *p1 = (const volatile uint32_t *)DMP_FB1_BASE + y * DMP_FB_W;
        for (uint32_t x = 28u; x < 920u; x += 2u) {
            if (p0[x] != header_bg_rgba) { fb0_drawn = 1; break; }
            if (p1[x] != header_bg_rgba) { fb1_drawn = 1; break; }
        }
    }
    if (fb0_drawn) {
        g_drawn_fb = 0;
        ui_copy_fb(DMP_FB1_BASE, DMP_FB0_BASE);
    } else if (fb1_drawn) {
        g_drawn_fb = 1;
        ui_copy_fb(DMP_FB0_BASE, DMP_FB1_BASE);
    }

    __asm volatile("dsb sy" ::: "memory");
}

void ui_copy_rect(uint32_t dst_base, uint32_t src_base, const ui_rect_t *r)
{
    uint32_t x = r->x, y = r->y;
    if (x >= LCD_W || y >= LCD_H)
        return;
    uint32_t xend = (x + r->w > LCD_W) ? LCD_W : (x + r->w);
    uint32_t yend = (y + r->h > LCD_H) ? LCD_H : (y + r->h);
    for (uint32_t yy = y; yy < yend; yy++) {
        volatile uint32_t *dst = (volatile uint32_t *)dst_base + yy * DMP_FB_W;
        const volatile uint32_t *src = (const volatile uint32_t *)src_base + yy * DMP_FB_W;
        for (uint32_t xx = x; xx < xend; xx++)
            dst[xx] = src[xx];
    }
}

/* Incremental variant: the GPU text pass drew into FB `ui_last_drawn_fb()`
 * (detected by the last full ui_fdl_end_sync); only the listed rects are
 * mirrored into the other buffer instead of the whole 960x640 frame. */
void ui_fdl_end_sync_rects(const ui_fdl_frame_t *st, const ui_rect_t *rects, uint32_t n)
{
    if (!st->active) {
        __asm volatile("dsb sy" ::: "memory");
        return;
    }
    fdl_restore_state(st);
    if (g_drawn_fb >= 0) {
        uint32_t src = (g_drawn_fb == 0) ? DMP_FB0_BASE : DMP_FB1_BASE;
        uint32_t dst = (g_drawn_fb == 0) ? DMP_FB1_BASE : DMP_FB0_BASE;
        for (uint32_t i = 0u; i < n; i++)
            ui_copy_rect(dst, src, &rects[i]);
    }
    __asm volatile("dsb sy" ::: "memory");
}

void ui_wait_gpu(void)
{
    egl_curr_fn egl_curr = (egl_curr_fn)FN_EGL_GET_CURR;
    if (egl_curr()) {
        void_fn vgFinish = (void_fn)FN_VG_FINISH;
        vgFinish();
    }
}

void ui_draw_chrome(const char *title, const char *subtitle, const char *footer_msg)
{
    (void)title;
    (void)subtitle;
    (void)footer_msg;
    /* Wait for any pending official DMP menu draw before CPU framebuffer fill */
    ui_wait_gpu();
    /* Header/footer bars are repainted below, so only the middle band needs COL_BG. */
    ui_fill_rect(0, 78, LCD_W, LCD_H - 78u - 56u, COL_BG);
    ui_fill_rect(0, 0, LCD_W, 74, COL_PANEL);
    ui_fill_rect(0, 74, LCD_W, 4, COL_ACCENT);
    ui_fill_rect(0, LCD_H - 56, LCD_W, 56, COL_PANEL);
    ui_fill_rect(0, LCD_H - 56, LCD_W, 2, COL_BORDER);
}

void ui_sleep_ticks(uint32_t ticks)
{
    sleep_fn fn = (sleep_fn)FN_SLEEP_MS;
    fn(ticks);
}

uint32_t ui_now32(void)
{
    /* CNTVCT is synchronized across all four cores; CNTPCT can carry a
     * per-core offset and makes a task that migrates look like it has been
     * running for hours. */
    uint32_t lo, hi;
    __asm__ volatile ("mrrc p15, 1, %0, %1, c14" : "=r"(lo), "=r"(hi));
    (void)hi;
    return lo;
}

uint32_t ui_timer_freq(void)
{
    uint32_t f;
    __asm__ volatile ("mrc p15, 0, %0, c14, c0, 0" : "=r"(f));
    return (f >= 1000000u && f <= 200000000u) ? f : 0u;
}

int ui_power_switch_is_off(void)
{
    return (*(volatile uint16_t *)GPIO_POWER_SW & 0x10u) != 0u;
}

uint32_t ui_poll_buttons(void)
{
    uint32_t b = 0u;
    uint32_t raw0 = *(volatile uint32_t *)KEY_POLLER_RAW0_VA;
    uint32_t raw2 = *(volatile uint32_t *)KEY_POLLER_RAW2_VA;

    if ((raw0 & 0x00000004u) || (raw2 & 0x00000004u)) b |= BTN_UP;
    if ((raw0 & 0x00000008u) || (raw2 & 0x00000008u)) b |= BTN_DOWN;
    if ((raw0 & 0x00000010u) || (raw2 & 0x00000010u)) b |= BTN_RIGHT;
    if ((raw0 & 0x00000020u) || (raw2 & 0x00000020u)) b |= BTN_LEFT;

    if ((raw0 & 0x00008000u) || ((*(volatile uint16_t *)GPIO_CENTER_SET & 0x10u) == 0u))
        b |= BTN_SET;

    if ((raw0 & 0x00010801u) ||
        (*(volatile uint16_t *)ADC_RAM_B1C6_VA >= 682u) ||
        ((*(volatile uint16_t *)GPIO_QMENU & 0x10u) == 0u) ||
        ((*(volatile uint16_t *)GPIO_SHUTTER_HALF & 0x10u) != 0u)) {
        b |= BTN_BACK;
    }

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

void ui_wait_release(uint32_t mask)
{
    for (int i = 0; i < 100 && (ui_poll_buttons() & mask); i++)
        ui_sleep_ticks(2u);
}

int ui_sd_open(const luminol_ctx_t *ctx, s5_file_t *f, const char *rel_path, int mode)
{
    if (!ctx || !ctx->file_open || !f || !rel_path)
        return -1;
    char drives[2];
    if (ctx->drive == 1u) {
        drives[0] = 'b';
        drives[1] = 'a';
    } else {
        drives[0] = 'a';
        drives[1] = 'b';
    }
    /* Verified from official 0x0685C660 + 0x065C6B64/BD8 callers:
     * disp=2 is OPEN_EXISTING (for read), disp=1 is CREATE_ALWAYS (for write). */
    int disp = (mode == 0) ? 2 : 1;
    char path[96];
    for (int d = 0; d < 2; d++) {
        char *p = path;
        char *end = path + sizeof(path);
        *p++ = drives[d];
        *p++ = ':';
        *p++ = '\\';
        *p = '\0';
        str_append(p, end, rel_path);
        mem_zero(f, sizeof(*f));
        if (ctx->file_open(f, path, disp, mode) == 0u)
            return d;
    }
    return -1;
}

int ui_sd_mkdir(const luminol_ctx_t *ctx, const char *rel_dir)
{
    if (!ctx || ctx->drive > 1u || !rel_dir || !rel_dir[0])
        return -1;
    char path[96];
    char *p = path;
    char *end = path + sizeof(path);
    *p++ = (ctx->drive == 1u) ? 'b' : 'a';
    *p++ = ':';
    *p++ = '\\';
    *p = '\0';
    str_append(p, end, rel_dir);
    return ((int (*)(const char *))FN_SD_MKDIR)(path);
}

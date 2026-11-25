/*
 * pvc03v OSD/key self-test payload.
 *
 * Runs at physical 0x88000000 with the MMU off.  Draws directly into OSD
 * plane A (0x8DC00000, 1024x720 visible, stride 4096, bytes [A,B,G,R])
 * and reads the QEMU virtual key controller at 0x7F03F000.
 *
 * Keys:
 *   arrows  move the box
 *   Enter   change box colour
 *   Space   flash the screen
 *   Esc     reset the box position
 *
 * This is an emulator self-test, not the camera firmware UI.
 */
#include <stdint.h>

#define OSD_BASE   0x8DC00000u
#define OSD_STRIDE 4096u
#define OSD_W      1024
#define OSD_H      720

#define KEY_BASE   0x7F03F000u
#define K_DOWN     0x00000001u
#define K_LEFT     0x00000002u
#define K_UP       0x00000008u
#define K_RIGHT    0x00000010u
#define K_CENTER   0x00000020u
#define K_PLAY     0x00000040u
#define K_DISPLAY  0x00000080u
#define K_SHUTTERF 0x00000800u
#define K_Q_MENU   0x00004000u

static inline void putpx(int x, int y, uint32_t c)
{
    if ((unsigned)x < OSD_W && (unsigned)y < OSD_H) {
        *(volatile uint32_t *)(OSD_BASE + y * OSD_STRIDE + x * 4) = c;
    }
}

static inline uint32_t rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    return ((uint32_t)r << 24) | ((uint32_t)g << 16) |
           ((uint32_t)b << 8) | a;
}

static void fill_rect(int x, int y, int w, int h, uint32_t c)
{
    int i, j;
    for (j = 0; j < h; j++) {
        for (i = 0; i < w; i++) {
            putpx(x + i, y + j, c);
        }
    }
}

static void frame_rect(int x, int y, int w, int h, uint32_t c)
{
    int i;
    for (i = 0; i < w; i++) {
        putpx(x + i, y, c);
        putpx(x + i, y + h - 1, c);
    }
    for (i = 0; i < h; i++) {
        putpx(x, y + i, c);
        putpx(x + w - 1, y + i, c);
    }
}

struct glyph {
    char c;
    uint8_t rows[7];
};

static const struct glyph font[] = {
    {'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}},
    {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}},
    {'D', {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
    {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}},
    {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'J', {0x01, 0x01, 0x01, 0x01, 0x11, 0x11, 0x0E}},
    {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}},
    {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
    {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
    {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}},
    {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}},
    {'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
    {'Y', {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}},
    {'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
    {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F}},
    {'3', {0x1F, 0x02, 0x04, 0x06, 0x01, 0x11, 0x0E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {':', {0x00, 0x04, 0x00, 0x00, 0x04, 0x00, 0x00}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}},
    {'/', {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10}},
    {'!', {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04}},
};

static const uint8_t *glyph_for(char c)
{
    unsigned i;
    for (i = 0; i < sizeof(font) / sizeof(font[0]); i++) {
        if (font[i].c == c) {
            return font[i].rows;
        }
    }
    return 0;
}

static void draw_char(int x, int y, char c, int scale, uint32_t col)
{
    const uint8_t *g = glyph_for(c);
    int gx, gy, sx, sy;

    if (!g) {
        return;
    }
    for (gy = 0; gy < 7; gy++) {
        for (gx = 0; gx < 5; gx++) {
            if (!((g[gy] >> (4 - gx)) & 1)) {
                continue;
            }
            for (sy = 0; sy < scale; sy++) {
                for (sx = 0; sx < scale; sx++) {
                    putpx(x + gx * scale + sx, y + gy * scale + sy, col);
                }
            }
        }
    }
}

static void draw_text(int x, int y, const char *s, int scale, uint32_t col)
{
    while (*s) {
        draw_char(x, y, *s, scale, col);
        x += 6 * scale;
        s++;
    }
}

static void delay(unsigned loops)
{
    volatile unsigned i;
    for (i = 0; i < loops; i++) {
        __asm__ volatile("nop");
    }
}

static void draw_uint(int x, int y, unsigned v, int scale, uint32_t col)
{
    char buf[12];
    int n = 0;
    if (v == 0) {
        buf[n++] = '0';
    }
    while (v) {
        buf[n++] = '0' + (v % 10);
        v /= 10;
    }
    while (n--) {
        draw_char(x, y, buf[n], scale, col);
        x += 6 * scale;
    }
}

static void draw_scene(int bx, int by, int color_idx, unsigned frames)
{
    static const uint32_t bars[8] = {
        0xFFFFFFFF, 0xFFFF00FF, 0x00FFFFFF, 0x00FF00FF,
        0xFF00FFFF, 0xFF0000FF, 0x0000FFFF, 0x202020FF,
    };
    static const uint32_t box_colors[4] = {
        0xFF8000FF, 0x00C0FFFF, 0x80FF40FF, 0xFF40C0FF,
    };
    uint32_t box = box_colors[color_idx & 3];
    int i;

    fill_rect(0, 0, OSD_W, OSD_H, rgba(18, 22, 30, 255));
    frame_rect(8, 8, OSD_W - 16, OSD_H - 16, rgba(80, 90, 110, 255));
    fill_rect(8, 8, OSD_W - 16, 56, rgba(40, 48, 64, 255));

    draw_text(28, 24, "PVC03V OSD KEY DEMO", 4, 0xFFFFFFFF);
    draw_text(760, 26, "FRAME", 3, 0xFF80C0FF);
    draw_uint(880, 26, frames, 3, 0xFF80C0FF);

    for (i = 0; i < 8; i++) {
        fill_rect(72 + i * 110, 110, 100, 100, bars[i]);
    }
    frame_rect(72, 110, 880, 100, rgba(200, 200, 200, 255));

    draw_text(72, 250, "ARROWS MOVE BOX", 3, 0xFFC0C0C0);
    draw_text(72, 286, "ENTER CHANGE COLOR", 3, 0xFFC0C0C0);
    draw_text(72, 322, "SPACE FLASH", 3, 0xFFC0C0C0);
    draw_text(72, 358, "ESC RESET", 3, 0xFFC0C0C0);

    draw_text(72, 430, "BOX", 3, 0xFF80C0FF);
    draw_uint(150, 430, (unsigned)bx, 3, 0xFFFFFFFF);
    draw_text(250, 430, "X", 3, 0xFF80C0FF);
    draw_uint(280, 430, (unsigned)by, 3, 0xFFFFFFFF);

    draw_text(72, 620, "KEYS", 3, 0xFF80C0FF);
    {
        static const char *names[8] = {
            "UP", "DOWN", "LEFT", "RIGHT", "ENTER", "SPACE", "ESC", "PLAY",
        };
        static const uint32_t bits[8] = {
            K_UP, K_DOWN, K_LEFT, K_RIGHT, K_CENTER, K_SHUTTERF,
            K_Q_MENU, K_PLAY,
        };
        uint32_t ks = *(volatile uint32_t *)KEY_BASE;

        for (i = 0; i < 8; i++) {
            int x = 150 + i * 100;
            uint32_t c = (ks & bits[i]) ? 0xFFFFFFFF : 0x303840FF;
            fill_rect(x, 620, 24, 24, c);
            frame_rect(x, 620, 24, 24, 0xFF808890);
            draw_text(x, 654, names[i], 2, 0xFFC0C0C0);
        }
    }

    fill_rect(bx, by, 96, 96, box);
    frame_rect(bx, by, 96, 96, 0xFFFFFFFF);
    fill_rect(bx + 38, by + 38, 20, 20, 0xFFFFFFFF);
}

int main(void)
{
    static const uint32_t box_colors[4] = {
        0xFF8000FF, 0x00C0FFFF, 0x80FF40FF, 0xFF40C0FF,
    };
    int bx = 460, by = 460;
    int color_idx = 0;
    unsigned frames = 0;
    uint32_t prev = 0;
    uint32_t k;

    draw_scene(bx, by, color_idx, frames);
    delay(200000);

    for (;;) {
        k = *(volatile uint32_t *)KEY_BASE;

        if ((k & K_LEFT) && bx > 16) {
            bx -= 8;
        }
        if ((k & K_RIGHT) && bx < OSD_W - 112) {
            bx += 8;
        }
        if ((k & K_UP) && by > 384) {
            by -= 8;
        }
        if ((k & K_DOWN) && by < OSD_H - 112) {
            by += 8;
        }
        if ((k & K_CENTER) && !(prev & K_CENTER)) {
            color_idx = (color_idx + 1) & 3;
            draw_scene(bx, by, color_idx, frames);
        }
        if ((k & K_SHUTTERF) && !(prev & K_SHUTTERF)) {
            fill_rect(0, 0, OSD_W, OSD_H, 0xFFFFFFFF);
            delay(120000);
            draw_scene(bx, by, color_idx, frames);
        }
        if ((k & K_Q_MENU) && !(prev & K_Q_MENU)) {
            bx = 460;
            by = 460;
            color_idx = 0;
            draw_scene(bx, by, color_idx, frames);
        }

        /* Redraw only the movable box.  Erase the old area with the
         * background colour, then draw the box at its new position. */
        if (k & (K_LEFT | K_RIGHT | K_UP | K_DOWN)) {
            fill_rect(bx - 8 > 8 ? bx - 8 : 8, by - 8 > 8 ? by - 8 : 8,
                      112, 112, rgba(18, 22, 30, 255));
            fill_rect(bx, by, 96, 96, box_colors[color_idx & 3]);
            frame_rect(bx, by, 96, 96, 0xFFFFFFFF);
            fill_rect(bx + 38, by + 38, 20, 20, 0xFFFFFFFF);
        }

        prev = k;
        frames++;
        delay(50000);
    }

    return 0;
}

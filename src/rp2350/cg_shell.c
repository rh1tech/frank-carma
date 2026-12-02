/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The boot shell, in the game's look: a steel tread plate splattered with
 * blood, the title in heavy outlined letters dripping blood, the boot log
 * in green in a riveted steel frame (the game's menu frame and fonts), and
 * the error screens; drawn into the framebuffer on screen with their own
 * palette until the engine starts. Nothing of the game's data is used:
 * the shell is up before the card is.
 *
 * Blood runs down the plate on both sides of the frame, moved in the vsync
 * callback on core 1 (cg_vsync_hook): it goes on while core 0 is busy, so
 * it and its data are in SRAM. It draws only beside the frame, where core
 * 0 never writes, and erases by drawing the plate again (plate() is a
 * function of the pixel's position: no copy of the screen is kept).
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "font6x8.h"
#include "hardware/clocks.h"
#include "hardware/structs/qmi.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"
#include "cg_platform.h"

#ifndef CG_VERSION
#define CG_VERSION "?"
#endif
#define BOARD_VARIANT_NAME CG_BOARD_ID /* the footer: frank-sdk's board id */

#define W CG_W
#define H CG_H

/* palette */
enum {
    C_BG = 0,    /* black: outlines */
    C_TEXT,      /* the game's menu green */
    C_HI,        /* white */
    C_ERR,       /* red */
    C_DIM,       /* dark green */
    C_PANEL,     /* the frame's screen */
    C_BEVEL_LT,  /* the frame's steel */
    C_BEVEL,
    C_BEVEL_DK,
    C_ERRBAR,
    C_WHITE,
    C_PLATE0,    /* the tread plate: dark .. light */
    C_PLATE1,
    C_PLATE2,
    C_PLATE3,
    C_PLATE_SH,  /* a diamond's shadow */
    C_BLOOD0,    /* blood: dark .. wet highlight */
    C_BLOOD1,
    C_BLOOD2,
    C_BLOOD3,
    C_TSHADOW,   /* the title's drop shadow */
    C_STRIP,     /* the footer's strip */
    C_TITLE,     /* 32 rows of gradient */
};
#define TITLE_ROWS 32

/* layout */
#define TITLE_Y 5
#define PX0 30 /* the frame */
#define PY0 47
#define PX1 (W - 30)
#define PY1 171
#define BEVEL 4
#define TX0 (PX0 + BEVEL + 5) /* text area */
#define TX1 (PX1 - BEVEL - 5)
#define SUB_Y (PY0 + BEVEL + 4)
#define SEP1_Y (SUB_Y + 20)
#define LOG_BOTTOM (PY1 - BEVEL - 2)
#define FOOT_Y 173 /* the strip under the frame: 3 lines */
#define LOG_COLS ((TX1 - TX0) / 6)

static uint8_t *scr;
static bool err_mode;
static int log_y0, log_rows, log_col, log_row;
static uint32_t shown_us;

/* ------------------------------------------------------------------ */
/* The plate (core 0 draws it once, core 1 again where blood ran)      */
/* ------------------------------------------------------------------ */

static uint32_t __not_in_flash_func(hash2)(uint32_t x, uint32_t y) {
    uint32_t h = x * 0x9e3779b1u ^ y * 0x85ebca77u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 13;
    return h;
}

/* blood splatters: each a blob of a few circles, a spray of drops round
 * it and a streak one way; made once from a few centres (splats_make) */
typedef struct {
    int16_t x, y;
    uint8_t r;
} splat_t;
#define MAX_SPOTS 160
static splat_t spots[MAX_SPOTS];
static int nspots;

static void spot(int x, int y, int r) {
    if (nspots < MAX_SPOTS) spots[nspots++] = (splat_t){(int16_t)x, (int16_t)y, (uint8_t)r};
}

static void splats_make(void) {
    static const splat_t centres[] = {
        {13, 32, 7}, {306, 118, 8}, {16, 148, 5}, {308, 60, 4}, {292, 14, 5}, {26, 92, 3}, {300, 182, 4}, {8, 186, 3},
    };
    /* 16 directions, x and y times 16 */
    static const int8_t dir[16][2] = {{16, 0}, {15, 6}, {11, 11}, {6, 15}, {0, 16}, {-6, 15}, {-11, 11}, {-15, 6},
                                      {-16, 0}, {-15, -6}, {-11, -11}, {-6, -15}, {0, -16}, {6, -15}, {11, -11}, {15, -6}};
    nspots = 0;
    for (unsigned i = 0; i < sizeof(centres) / sizeof(centres[0]); i++) {
        const int cx = centres[i].x, cy = centres[i].y, r = centres[i].r;
        uint32_t h = 0x7f4a7c15u * (i + 1);
#define NEXT() (h = h * 1664525u + 1013904223u, h >> 16)
        spot(cx, cy, r); /* the blob, lumpy */
        for (int k = 0; k < 3; k++) {
            int d = (int)(NEXT() & 15);
            spot(cx + dir[d][0] * r / 32, cy + dir[d][1] * r / 32, r * 2 / 3);
        }
        for (int k = 0; k < 9; k++) { /* the spray */
            int d = (int)(NEXT() & 15), dist = r + 2 + (int)(NEXT() % (unsigned)(r * 2 + 1));
            spot(cx + dir[d][0] * dist / 16, cy + dir[d][1] * dist / 16, (int)(NEXT() % 3));
        }
        int d = (int)(NEXT() & 15); /* the streak, thinning */
        for (int k = 1; k < 6; k++) {
            int dist = r + k * 3;
            spot(cx + dir[d][0] * dist / 16, cy + dir[d][1] * dist / 16, (r * (6 - k)) / 9);
        }
#undef NEXT
    }
}

static uint8_t __not_in_flash_func(plate)(int x, int y) {
    for (int i = 0; i < nspots; i++) {
        int dx = x - spots[i].x, dy = y - spots[i].y, r = spots[i].r;
        int d = dx * dx + dy * dy;
        if (d <= r * r)
            return d <= (r - 2) * (r - 2) && dx + dy < -r / 2 ? C_BLOOD3 : d < (r - 1) * (r - 1) ? C_BLOOD2 : C_BLOOD1;
        if (d <= (r + 1) * (r + 1) && r) return C_BLOOD0; /* the dry rim */
    }
    /* diamond plate: short raised bars on an 8-pixel grid, crossed cell by cell */
    int cx = x >> 3, cy = y >> 3, u = (x & 7) - 3, v = (y & 7) - 3;
    int a = ((cx + cy) & 1) ? u + v : u - v; /* along the bar */
    int b = ((cx + cy) & 1) ? u - v : u + v; /* across it */
    uint32_t n = hash2((uint32_t)x, (uint32_t)y);
    if (a >= -4 && a <= 4 && b >= -1 && b <= 1) {
        if (b == -1) return C_PLATE3; /* lit from the top left */
        if (b == 1) return C_PLATE_SH;
        return (n & 7) ? C_PLATE2 : C_PLATE3;
    }
    /* the plate: grime, and here and there a scratch */
    if ((n & 0x1ff) == 0) return C_PLATE2;
    return (n & 3) ? C_PLATE1 : C_PLATE0;
}

static bool __not_in_flash_func(beside_frame)(int x, int y) {
    return (unsigned)x < W && (unsigned)y < H && (x < PX0 - 1 || x > PX1) && y > TITLE_Y + 2;
}

/* ------------------------------------------------------------------ */
/* Blood running down (core 1, between its jobs)                       */
/* ------------------------------------------------------------------ */

#define NDRIPS 16

typedef struct {
    int16_t x;
    int16_t head, tail; /* in 1/16 pixel */
    uint8_t speed;      /* 1/16 pixel a frame */
    uint8_t len;        /* pixels before the tail follows */
    uint8_t wide;
} drip_t;

static drip_t drips[NDRIPS];
static uint32_t drip_seed = 0x5bd1e995u;
static uint8_t *volatile drip_scr;
static volatile bool drip_busy;
static uint32_t drip_frame;

static uint32_t __not_in_flash_func(drip_rand)(void) {
    drip_seed = drip_seed * 1664525u + 1013904223u;
    return drip_seed >> 8;
}

static void __not_in_flash_func(drip_spawn)(drip_t *d) {
    int side = (int)(drip_rand() & 1);
    int span = PX0 - 5;
    d->x = (int16_t)(side ? PX1 + 3 + (int)(drip_rand() % (unsigned)span) : 2 + (int)(drip_rand() % (unsigned)span));
    int y = TITLE_Y + 4 + (int)(drip_rand() % 60);
    d->head = d->tail = (int16_t)(y << 4);
    d->speed = (uint8_t)(3 + drip_rand() % 10);
    d->len = (uint8_t)(10 + drip_rand() % 40);
    d->wide = (uint8_t)(drip_rand() % 3 != 0);
}

static void __not_in_flash_func(drip_px)(uint8_t *f, int x, int y, uint8_t c) {
    if (beside_frame(x, y)) f[y * W + x] = c;
}

/* once a frame: each drip runs on a little; its tip is the wet highlight,
 * its trail darkens; once long enough, the trail dries up from the top */
static void __not_in_flash_func(drips_idle)(void) {
    uint8_t *f = drip_scr;
    if (!f || drip_frame == cg_vsync_count) return;
    drip_busy = true;
    __dmb();
    if (drip_scr) { /* not stopped meanwhile */
        drip_frame = cg_vsync_count;
        for (int i = 0; i < NDRIPS; i++) {
            drip_t *d = &drips[i];
            int h0 = d->head >> 4;
            d->head = (int16_t)(d->head + d->speed);
            int h1 = d->head >> 4;
            for (int y = h0 - 1; y <= h1 + 1; y++) { /* the body, then the tip */
                uint8_t c = y >= h1 ? C_BLOOD3 : y >= h1 - 2 ? C_BLOOD2 : C_BLOOD1;
                drip_px(f, d->x, y, c);
                if (d->wide) drip_px(f, d->x + 1, y, y >= h1 ? C_BLOOD2 : C_BLOOD0);
            }
            if (d->wide) { /* the drop at the tip is wider: the trail behind it narrows */
                drip_px(f, d->x - 1, h1 + 1, C_BLOOD1);
                drip_px(f, d->x + 2, h1 + 1, C_BLOOD0);
                drip_px(f, d->x - 1, h1 - 2, plate(d->x - 1, h1 - 2));
                drip_px(f, d->x + 2, h1 - 2, plate(d->x + 2, h1 - 2));
                drip_px(f, d->x - 1, h1 - 1, plate(d->x - 1, h1 - 1));
                drip_px(f, d->x + 2, h1 - 1, plate(d->x + 2, h1 - 1));
            }
            if (h1 - (d->tail >> 4) > d->len) { /* the trail dries from the top */
                int t0 = d->tail >> 4;
                d->tail = (int16_t)(d->tail + d->speed);
                for (int y = t0; y < (d->tail >> 4); y++) {
                    if (beside_frame(d->x, y)) f[y * W + d->x] = plate(d->x, y);
                    if (d->wide && beside_frame(d->x + 1, y)) f[y * W + d->x + 1] = plate(d->x + 1, y);
                }
            }
            if ((d->tail >> 4) >= H) drip_spawn(d);
        }
    }
    drip_busy = false;
}

static void drips_stop(void) {
    drip_scr = NULL;
    cg_core1_idle = NULL;
    __dmb();
    while (drip_busy) tight_loop_contents();
}

static void drips_start(uint8_t *f) {
    for (int i = 0; i < NDRIPS; i++) {
        drip_spawn(&drips[i]);
        /* not all at the top at once */
        int y = TITLE_Y + 4 + (int)(drip_rand() % (H - 20));
        drips[i].head = drips[i].tail = (int16_t)(y << 4);
    }
    drip_frame = cg_vsync_count;
    drip_scr = f;
    cg_core1_idle = drips_idle;
}

/* ------------------------------------------------------------------ */
/* Drawing                                                             */
/* ------------------------------------------------------------------ */

static void fill(int x0, int y0, int x1, int y1, uint8_t c) {
    for (int y = y0; y < y1; y++) memset(scr + y * W + x0, c, (size_t)(x1 - x0));
}

static void put(int x, int y, uint8_t c) {
    if ((unsigned)x < W && (unsigned)y < H) scr[y * W + x] = c;
}

static void palette(void) {
    static const uint8_t base[C_TITLE * 3] = {
        0, 0, 0,        /* bg, outlines */
        96, 216, 72,    /* text: the menus' green */
        240, 240, 232,  /* highlight */
        255, 64, 40,    /* error */
        52, 120, 44,    /* dim */
        8, 12, 8,       /* the frame's screen */
        176, 178, 186,  /* steel light */
        112, 114, 122,  /* steel */
        48, 49, 54,     /* steel dark */
        150, 12, 6,     /* error bar */
        255, 255, 255,  /* white */
        38, 39, 43,     /* plate */
        50, 51, 56,
        84, 86, 94,
        150, 152, 162,
        14, 14, 16,     /* plate shadow */
        70, 0, 0,       /* blood */
        122, 6, 4,
        176, 16, 10,
        232, 64, 44,
        36, 0, 0,       /* title shadow */
        10, 8, 8,       /* footer strip */
    };
    uint8_t rgb[256 * 3];
    memset(rgb, 0, sizeof(rgb));
    memcpy(rgb, base, sizeof(base));
    /* the title: yellow at the top, through orange to blood red */
    for (int i = 0; i < TITLE_ROWS; i++) {
        uint8_t *p = rgb + (C_TITLE + i) * 3;
        int r, g, b;
        if (i < 6) {
            r = 255; g = 236 - i * 8; b = 120 - i * 16;
        } else if (i < 16) {
            int k = i - 6;
            r = 255; g = 188 - k * 13; b = 24 - k * 2;
        } else {
            int k = i - 16;
            r = 232 - k * 8; g = 58 - k * 4; b = 16 - k;
        }
        p[0] = (uint8_t)(r < 0 ? 0 : r);
        p[1] = (uint8_t)(g < 0 ? 0 : g);
        p[2] = (uint8_t)(b < 0 ? 0 : b);
    }
    cg_video_set_palette_now(rgb, 3);
}

static void glyph(int x, int y, char ch, uint8_t c) {
    unsigned u = (unsigned char)ch;
    const uint8_t *g = font6x8[(u >= 32 && u < 127) ? u - 32 : '?' - 32];
    for (int r = 0; r < 8; r++)
        for (int k = 0; k < 6; k++)
            if (g[r] & (0x80 >> k)) scr[(y + r) * W + x + k] = c;
}

static void text(int x, int y, const char *s, uint8_t c) {
    for (; *s; s++, x += 6) glyph(x, y, *s, c);
}

static void text_center(int y, const char *s, uint8_t c) {
    text((W - 6 * (int)strlen(s)) / 2, y, s, c);
}

/* the title: the font at 4x, bold, leaning forward; a drop shadow, a
 * black outline, the gradient, and blood running off the letters */
#define T_SCALE 4
static bool title_bit(const char *s, int n, int tx, int ty) {
    /* tx, ty in the title's unslanted pixels; bold: a pixel to the left too */
    if (ty < 0 || ty >= 8 * T_SCALE) return false;
    for (int dx = 0; dx <= 1; dx++) {
        int x = tx - dx;
        if (x < 0 || x >= n * 6 * T_SCALE) continue;
        int ci = x / (6 * T_SCALE), k = (x % (6 * T_SCALE)) / T_SCALE;
        const uint8_t *g = font6x8[(unsigned char)s[ci] - 32];
        if (g[ty / T_SCALE] & (0x80 >> k)) return true;
    }
    return false;
}

static void title(const char *s) {
    const int n = (int)strlen(s), tw = n * 6 * T_SCALE + 1, th = 8 * T_SCALE;
    const int x0 = (W - tw - th / 4) / 2;
    /* lean: the top row is th/4 pixels right of the bottom */
#define T_LEAN(ty) ((th - 1 - (ty)) / 4)
    for (int ty = -3; ty < th + 4; ty++)
        for (int tx = -3; tx < tw + 3; tx++) {
            int x = x0 + tx + T_LEAN(ty), y = TITLE_Y + ty;
            if (title_bit(s, n, tx, ty)) {
                put(x, y, (uint8_t)(C_TITLE + ty));
                continue;
            }
            /* the outline: within 2 pixels of a letter */
            bool edge = false;
            for (int dy = -2; dy <= 2 && !edge; dy++)
                for (int dx = -2; dx <= 2 && !edge; dx++)
                    if (dx * dx + dy * dy <= 5 && title_bit(s, n, tx + dx, ty + dy)) edge = true;
            if (edge) {
                put(x, y, C_BG);
            } else if (title_bit(s, n, tx - 3, ty - 3) || title_bit(s, n, tx - 4, ty - 2)) {
                put(x, y, C_TSHADOW); /* the shadow, down and right */
            }
        }
    /* blood off the bottom of some letters: where a letter's bottom row
     * is set, now and then a drip, its length from the position */
    for (int tx = 2; tx < tw - 2; tx += 3) {
        if (!title_bit(s, n, tx, th - 1) || hash2((uint32_t)tx, 7u) % 5) continue;
        int len = 3 + (int)(hash2((uint32_t)tx, 11u) % 9);
        int x = x0 + tx + T_LEAN(th - 1);
        for (int k = 0; k < len; k++) {
            uint8_t c = k >= len - 2 ? C_BLOOD3 : k >= len - 4 ? C_BLOOD2 : C_BLOOD1;
            put(x, TITLE_Y + th + k, c);
            put(x + 1, TITLE_Y + th + k, k < len - 1 ? C_BLOOD0 : C_BG);
            put(x - 1, TITLE_Y + th + k, C_BG);
            put(x + 2, TITLE_Y + th + k, C_BG);
        }
        put(x, TITLE_Y + th + len, C_BG);
        put(x + 1, TITLE_Y + th + len, C_BG);
    }
#undef T_LEAN
}

static void separator(int y) {
    fill(TX0, y, TX1, y + 1, C_DIM);
}

static void rivet(int x, int y) {
    fill(x, y, x + 4, y + 4, C_BEVEL_DK);
    fill(x, y, x + 3, y + 3, C_BEVEL);
    put(x, y, C_BEVEL_LT);
    put(x + 1, y, C_BEVEL_LT);
    put(x, y + 1, C_BEVEL_LT);
}

/* the game's menu frame: brushed steel, the corners cut, riveted, around
 * a dark screen */
static void panel(void) {
    for (int y = PY0; y < PY1; y++)
        for (int x = PX0; x < PX1; x++) {
            /* cut corners */
            int cx = x < PX0 + 6 ? PX0 + 6 - x : x >= PX1 - 6 ? x - (PX1 - 7) : 0;
            int cy = y < PY0 + 6 ? PY0 + 6 - y : y >= PY1 - 6 ? y - (PY1 - 7) : 0;
            if (cx + cy > 6) continue;
            uint32_t n = hash2((uint32_t)x, (uint32_t)y >> 1);
            uint8_t c = (n & 7) == 0 ? C_BEVEL_LT : (n & 7) < 6 ? C_BEVEL : C_BEVEL_DK;
            if (cx + cy == 6 || y == PY0 || x == PX0) c = (y < PY0 + 3 || x < PX0 + 3) ? C_BEVEL_LT : C_BEVEL_DK;
            else if (y == PY1 - 1 || x == PX1 - 1) c = C_BEVEL_DK;
            scr[y * W + x] = c;
        }
    /* the screen, sunk in */
    fill(PX0 + BEVEL - 1, PY0 + BEVEL - 1, PX1 - BEVEL + 1, PY0 + BEVEL, C_BEVEL_DK);
    fill(PX0 + BEVEL - 1, PY0 + BEVEL - 1, PX0 + BEVEL, PY1 - BEVEL + 1, C_BEVEL_DK);
    fill(PX0 + BEVEL, PY1 - BEVEL, PX1 - BEVEL + 1, PY1 - BEVEL + 1, C_BEVEL_LT);
    fill(PX1 - BEVEL, PY0 + BEVEL, PX1 - BEVEL + 1, PY1 - BEVEL + 1, C_BEVEL_LT);
    fill(PX0 + BEVEL, PY0 + BEVEL, PX1 - BEVEL, PY1 - BEVEL, C_PANEL);
    rivet(PX0 + 2, PY0 + 8);
    rivet(PX1 - 6, PY0 + 8);
    rivet(PX0 + 2, PY1 - 12);
    rivet(PX1 - 6, PY1 - 12);
}

static void footer(const char *hint) {
    char line[64];
    fill(PX0, FOOT_Y - 1, PX1, H, C_STRIP);
    fill(PX0, FOOT_Y - 1, PX1, FOOT_Y, C_BLOOD1);
    if (hint) {
        text_center(FOOT_Y + 1, hint, C_HI);
    } else {
        unsigned sys = (unsigned)(clock_get_hz(clk_sys) / 1000000);
        unsigned psram = sys / ((qmi_hw->m[1].timing & QMI_M1_TIMING_CLKDIV_BITS) >> QMI_M1_TIMING_CLKDIV_LSB);
        unsigned flash = sys / ((qmi_hw->m[0].timing & QMI_M0_TIMING_CLKDIV_BITS) >> QMI_M0_TIMING_CLKDIV_LSB);
        snprintf(line, sizeof(line), "%s  CPU %u  PSRAM %u  FLASH %u MHz", BOARD_VARIANT_NAME, sys, psram, flash);
        text_center(FOOT_Y + 1, line, C_DIM);
    }
    text_center(FOOT_Y + 10, "Port (c) 2026 Mikhail Matveev", C_TEXT);
    text_center(FOOT_Y + 19, "github.com/rh1tech/frank-carma", C_BLOOD3);
}

/* the whole screen; error: the red bar over the log */
static void screen(const char *error, const char *hint) {
    drips_stop();
    scr = cg_video_front();
    palette();
    splats_make();
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) scr[y * W + x] = plate(x, y);
    title("CARMAGEDDON");
    panel();
    text_center(SUB_Y, "for RP2350  -  frank-carma " CG_VERSION, C_HI);
    text_center(SUB_Y + 10, "Carmageddon (c) 1997 Stainless Software", C_DIM);
    separator(SEP1_Y);
    err_mode = error != NULL;
    log_y0 = SEP1_Y + 4;
    if (err_mode) {
        fill(TX0, log_y0, TX1, log_y0 + 12, C_ERRBAR);
        fill(TX0, log_y0, TX1, log_y0 + 1, C_ERR);
        text_center(log_y0 + 2, error, C_WHITE);
        log_y0 += 16;
    }
    log_rows = (LOG_BOTTOM - log_y0) / 9;
    log_col = log_row = 0;
    footer(hint);
    drips_start(scr);
    cg_shell_active = true;
}

void cg_shell_welcome(void) {
    screen(NULL, NULL);
    shown_us = time_us_32();
}

void cg_shell_error(const char *title, const char *hint) {
    screen(title, hint);
}

bool cg_shell_active; /* on screen, the engine's palette held (cg_video.c) */

/* the engine is about to start: the welcome stays up min_ms at least, and
 * on through the engine's start, until its first frame */
void cg_shell_end(unsigned min_ms) {
    while (time_us_32() - shown_us < min_ms * 1000u) tight_loop_contents();
    scr = NULL; /* no more log lines on the screen */
}

void cg_shell_release(void) {
    drips_stop();
    scr = NULL;
    cg_shell_active = false;
}

/* ------------------------------------------------------------------ */
/* The log                                                             */
/* ------------------------------------------------------------------ */

static void log_scroll(void) {
    int top = log_y0 * W;
    memmove(scr + top, scr + top + 9 * W, (size_t)(9 * W * (log_rows - 1)));
    fill(TX0, log_y0 + 9 * (log_rows - 1), TX1, log_y0 + 9 * log_rows, C_PANEL);
    log_row = log_rows - 1;
}

static void log_newline(void) {
    log_col = 0;
    if (++log_row >= log_rows) log_scroll();
}

static void log_putc(char ch, uint8_t c) {
    if (ch == '\n') {
        log_newline();
        return;
    }
    if (ch == '\r') { /* the line is written again: what was there goes */
        log_col = 0;
        fill(TX0, log_y0 + log_row * 9, TX1, log_y0 + log_row * 9 + 9, C_PANEL);
        return;
    }
    if (log_col >= LOG_COLS) log_newline();
    int x = TX0 + log_col * 6, y = log_y0 + log_row * 9;
    fill(x, y, x + 6, y + 9, C_PANEL);
    glyph(x, y, ch, c);
    log_col++;
}

static void log_vprint(uint8_t c, const char *fmt, va_list ap) {
    char buf[256];
    vsnprintf(buf, sizeof(buf), fmt, ap);
    printf("%s", buf);
    if (!scr) return;
    /* word wrap */
    for (const char *s = buf; *s;) {
        if (*s != ' ' && *s != '\n' && *s != '\r') {
            int n = 0;
            while (s[n] && s[n] != ' ' && s[n] != '\n' && s[n] != '\r') n++;
            if (log_col > 0 && log_col + n > LOG_COLS) log_newline();
            while (n--) log_putc(*s++, c);
        } else {
            if (*s == ' ' && log_col >= LOG_COLS) log_newline();
            else log_putc(*s, c);
            s++;
        }
    }
}

void cg_con_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_vprint(C_TEXT, fmt, ap);
    va_end(ap);
}

void cg_con_highlight(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_vprint(C_HI, fmt, ap);
    va_end(ap);
}

void cg_con_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_vprint(C_ERR, fmt, ap);
    va_end(ap);
}

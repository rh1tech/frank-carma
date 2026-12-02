/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Video: one 320x200 8-bit SRAM framebuffer on frank-sdk's video
 * (frank/video.h: 320x240 shown 2x2 at 640x480 on HDMI, VGA or composite,
 * the output's interrupt on core 1), its rows 20..219, black above and
 * below. The output's row callback returns the framebuffer's rows as they
 * are; frank-sdk turns them into the output's pixels through the palette.
 *
 * A finished frame (the game's back buffer, in SRAM) is copied in by core 1
 * (cg_video_show, from the rasteriser's queue) while the scanout is outside
 * the picture's rows (cg_video_copy_window): the bottom bar, the vertical
 * blanking and the top bar. No tearing, and one framebuffer instead of two:
 * 64 KB of SRAM for the game's hot code.
 *
 * Palette changes are taken by the output at its vertical blanking.
 * Everything the output's interrupt touches is in SRAM.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "frank/platform.h"
#include "frank/video.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"
#include "cg_platform.h"

#define TOP ((FRANK_VIDEO_H - CG_H) / 2) /* the first row of the picture */

static uint8_t fb[CG_W * CG_H] __attribute__((aligned(4)));

static volatile uint32_t last_row; /* the row callback's last row */
static uint8_t pal_rgb[768];       /* the palette on screen ("shot") */
static uint8_t pal_next[768];      /* the engine's, held while the boot shell is up */
static bool pal_held;              /* pal_next: shown with the next frame */

volatile uint32_t cg_vsync_count;

static void __not_in_flash_func(on_vsync)(void) {
    cg_vsync_count++;
}

static const uint8_t *__not_in_flash_func(on_row)(uint32_t row) {
    last_row = row;
    if (row < TOP || row >= TOP + CG_H) return NULL; /* the bars */
    return fb + (row - TOP) * CG_W;
}

void cg_video_init(void) {
    frank_video_init();
    frank_video_set_row_callback(on_row);
    frank_video_set_vsync_callback(on_vsync);
}

void cg_video_wait_vsync(void) {
    uint32_t n = cg_vsync_count;
    while (cg_vsync_count == n) tight_loop_contents();
}

/* the framebuffer can be written without tearing: the row callback has
 * read the picture's last row, or is still well above its first (the
 * outputs ask for a row up to 8 rows ahead of the scan line); in the
 * vertical blanking it does not run */
bool cg_vsync = true; /* false: copy at once (it may tear) */

bool __not_in_flash_func(cg_video_copy_window)(void) {
    if (!cg_vsync) return true;
    uint32_t r = last_row;
    return r >= TOP + CG_H - 1 || r + 10 < TOP;
}

/* core 1, in the window: the new frame */
void __not_in_flash_func(cg_video_show)(const uint8_t *src) {
    const uint32_t *s = (const uint32_t *)src;
    uint32_t *d = (uint32_t *)fb;
    for (int i = 0; i < CG_W * CG_H / 4; i += 4) {
        d[i] = s[i];
        d[i + 1] = s[i + 1];
        d[i + 2] = s[i + 2];
        d[i + 3] = s[i + 3];
    }
}

/* core 0, a frame is presented: the boot shell goes with the first one */
void cg_video_frame(void) {
    if (cg_shell_active) {
        cg_shell_release(); /* the engine's first frame */
        frank_boot_ok();    /* the game is up: this boot counts as good */
        if (pal_held) {
            pal_held = false;
            memcpy(pal_rgb, pal_next, sizeof(pal_rgb));
            frank_video_set_palette(pal_rgb, 3);
        }
    }
}

/* palette: 256 RGB triplets, stride bytes apart. While the boot shell is
 * on screen the engine's palette is only kept, and shown with its first
 * frame. frank_video_set_palette() waits while the one before is not shown
 * yet (it is taken at the vertical blanking). */
static void load_palette(const uint8_t *rgb, int stride, bool show) {
    uint8_t *dst = show ? pal_rgb : pal_next;
    for (int i = 0; i < 256; i++)
        memcpy(dst + 3 * i, rgb + i * stride, 3);
    if (show)
        frank_video_set_palette(pal_rgb, 3);
    else
        pal_held = true;
}

void cg_video_set_palette(const uint8_t *rgb, int stride) {
    load_palette(rgb, stride, !cg_shell_active);
}

void cg_video_set_palette_now(const uint8_t *rgb, int stride) {
    load_palette(rgb, stride, true);
}

/* the screen as shown: the boot shell draws into it */
uint8_t *cg_video_front(void) {
    return fb;
}

/* the palette on screen, 256 RGB triplets */
const uint8_t *cg_video_palette_rgb(void) {
    return pal_rgb;
}

/* the game's render targets (frank.c points its back buffer and z-buffer
 * here): the span loops read and write them, SRAM is many times faster than
 * PSRAM for that */
static uint8_t game_back[CG_W * CG_H] __attribute__((aligned(8)));
static uint16_t game_depth[CG_W * CG_H] __attribute__((aligned(8)));

void *cg_game_back_buffer(void) {
    return game_back;
}

void *cg_game_depth_buffer(void) {
    return game_depth;
}

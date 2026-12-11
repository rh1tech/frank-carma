/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* The RP2350 side of the port (src/rp2350/cg_*.c), as called from the
 * dethrace harness backends (dethrace/src/harness/{platforms,os,audio}/frank.c). */

#ifndef CG_PLATFORM_H
#define CG_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "platform.h"

/* The screen: 320x200 8-bit framebuffers, shown doubled on 640x480 (HDMI,
 * VGA or composite) with black bars of 40 lines above and below (cg_video.c). */
#define CG_W 320
#define CG_H 200
#define CG_GAME_H CG_H

#define CG_BASEDIR "/carma"

/* the heap (platform.c, frank-sdk's: malloc in PSRAM, free and realloc
 * for either) */
void cg_heap_report(void);
void *cg_sram_malloc(size_t n); /* SRAM, for what the hot loops touch */

/* cg_video.c */
void cg_video_init(void);
void cg_video_frame(void);
bool cg_video_copy_window(void);
void cg_video_show(const uint8_t *src);
void cg_video_set_palette(const uint8_t *rgb, int stride);
void cg_video_set_palette_now(const uint8_t *rgb, int stride);
void cg_video_wait_vsync(void);
extern volatile uint32_t cg_vsync_count;
uint8_t *cg_video_front(void);
const uint8_t *cg_video_palette_rgb(void);
/* the game's render targets in SRAM: its back buffer (CG_W x CG_H, 8-bit)
 * and z-buffer (16-bit) */
void *cg_game_back_buffer(void);
void *cg_game_depth_buffer(void);

/* cg_shell.c: the welcome and error screens, the boot log */
void cg_shell_welcome(void);
void cg_shell_error(const char *title, const char *hint);
void cg_shell_end(unsigned min_ms);
void cg_shell_release(void);
extern bool cg_shell_active;
void cg_con_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void cg_con_highlight(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void cg_con_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* cg_input.c: USB HID keyboard, mouse and gamepad, and keys typed on the
 * console ("~C key 28 1~"): keys as HID usages (0xE0 Ctrl, 0xE1 Shift,
 * 0xE2 Alt) */
typedef void (*cg_key_cb_t)(int hid_usage, int down);
void cg_input_poll(void);
void cg_input_set_key_callback(cg_key_cb_t cb);
void cg_input_mouse(int *dx, int *dy, int *buttons);
int cg_input_any_key(void);

/* cg_sound.c: the output ring, filled by the mixer (audio/frank.c) */
typedef void (*cg_mix_fn_t)(int16_t *lr, int frames); /* interleaved stereo */
void cg_sound_init(cg_mix_fn_t mix);
extern bool cg_hdmi_sound;   /* "-hdmisound" in args.txt: the sound on HDMI */
void cg_sound_service(void);

/* cg_music.c: the CD music from /carma/MUSIC/TrackNN.wav */
bool cg_music_available(void);
bool cg_music_play(int track);
void cg_music_stop(void);
bool cg_music_playing(void);
void cg_music_set_volume(int volume); /* 0..255 */
void cg_music_service(void);          /* core 0: the file read ahead */
void cg_music_mix(int16_t *lr, int frames); /* core 1: added to the mix */
int cg_sound_rate(void);
void cg_sound_core1(void);
void cg_core1_sync(void);

/* cg_port.c */
void cg_core1_main(void);
extern void (*volatile cg_core1_idle)(void);
void __attribute__((noreturn)) cg_halt(const char *msg);
void cg_console_poll(void);
void cg_console_init(void); /* our commands over frank-sdk's of the same name */
float cg_take_fps(void);
void cg_frame_done(void);
uint32_t cg_ticks_ms(void);
uint32_t cg_time_us(void);
void cg_sleep_ms(uint32_t ms);

#endif /* CG_PLATFORM_H */

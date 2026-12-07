/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Core 1 (HDMI), the console (magic strings and "~C ...~" commands), the
 * frame counter, and the end of the program: exit() and fatal errors
 * reboot the board.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cg_platform.h"
#include "frank/input.h"
#include "frank/platform.h"
#include "frank/video.h"
#include "frank_queue.h"
#include "hardware/structs/xip_ctrl.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"
#if CG_USB_CONSOLE
#include "cdc_xfer.h"
#endif

/* ------------------------------------------------------------------ */
/* Core 1: the video output's interrupt (frank_video_run binds it to   */
/* this core), the rasteriser and the sound between its interrupts      */
/* ------------------------------------------------------------------ */

/* run at each wake up: the boot shell's animation */
void (*volatile cg_core1_idle)(void);

/* core 1's loop count: cg_core1_sync waits for it to move on twice, so the
 * mixer is out of any block that used what the game is about to free */
static volatile uint32_t core1_loops;

/* frank_video_run calls it over and over between the output's interrupts:
 * the rasteriser's queue (frank_queue.c), a few primitives at a time, then
 * the sound. With nothing queued core 1 sleeps until an event (the output's
 * interrupt, or core 0's sev with new work). */
static void __not_in_flash_func(core1_idle)(void) {
    if (!FrankPrimService(4)) __wfe();
    extern void cg_prof_core1_poll(void);
    cg_prof_core1_poll();
    void (*idle)(void) = cg_core1_idle;
    if (idle) idle();
    cg_sound_core1();
    core1_loops++;
}

void __not_in_flash_func(cg_core1_main)(void) {
    frank_video_run(core1_idle);
}

void cg_core1_sync(void) {
    uint32_t n = core1_loops;
    uint32_t t0 = time_us_32();
    while (core1_loops - n < 2 && time_us_32() - t0 < 20000) tight_loop_contents();
}

/* ------------------------------------------------------------------ */
/* Frames                                                              */
/* ------------------------------------------------------------------ */

static uint32_t frames, fps_t0, all_frames, stats_t0;

uint32_t __not_in_flash_func(cg_time_us)(void) {
    return time_us_32();
}

/* "freeze": the game's clock stops (the scene stays still, it is drawn on:
 * a benchmark that repeats) */
static volatile bool ticks_frozen;
static uint32_t ticks_at_freeze;

uint32_t cg_ticks_ms(void) {
    if (ticks_frozen) return ticks_at_freeze;
    return (uint32_t)(time_us_64() / 1000);
}

void cg_sleep_ms(uint32_t ms) {
    sleep_ms(ms);
}

/* a frame was shown: every 5 s, the frame rate on the console */
void cg_frame_done(void) {
    extern void cg_prof_poll(void);
    cg_prof_poll();
    frank_watchdog_feed();
    cg_music_service(); /* the CD music read ahead */
    frames++;
    all_frames++;
    uint32_t now = time_us_32();
    if (now - stats_t0 >= 5000000) {
        float fps = (all_frames * 1e6f) / (float)(now - stats_t0);
        extern volatile uint32_t frank_prim_wait_us, frank_prim_busy_us, frank_prim_frame_wait_us;
        uint32_t acc = xip_ctrl_hw->ctr_acc, hit = xip_ctrl_hw->ctr_hit;
        xip_ctrl_hw->ctr_acc = 0;
        xip_ctrl_hw->ctr_hit = 0;
        extern volatile uint32_t frank_prim_c0_prims, frank_prim_c1_prims;
        extern uint32_t gFrank_phase_us[4];
        extern volatile uint32_t frank_wait_reserve_us, frank_wait_slot_us, frank_wait_drain_us;
        printf("core 0 waits: queue full %lu, slot %lu, drain %lu ms\n", (unsigned long)(frank_wait_reserve_us / 1000),
               (unsigned long)(frank_wait_slot_us / 1000), (unsigned long)(frank_wait_drain_us / 1000));
        frank_wait_reserve_us = frank_wait_slot_us = frank_wait_drain_us = 0;
        printf("core 0 phases: pre %lu, scene %lu, post %lu, game %lu ms\n", (unsigned long)(gFrank_phase_us[0] / 1000),
               (unsigned long)(gFrank_phase_us[1] / 1000), (unsigned long)(gFrank_phase_us[2] / 1000),
               (unsigned long)(gFrank_phase_us[3] / 1000));
        memset(gFrank_phase_us, 0, sizeof(gFrank_phase_us));
        extern volatile uint32_t frank_prim_pairable, frank_prim_c0_free;
        printf("prims: core 0 %lu, core 1 %lu (pairable %lu, core 0 free at %lu)\n", (unsigned long)frank_prim_c0_prims,
               (unsigned long)frank_prim_c1_prims, (unsigned long)frank_prim_pairable, (unsigned long)frank_prim_c0_free);
        frank_prim_c0_prims = frank_prim_c1_prims = frank_prim_pairable = frank_prim_c0_free = 0;
        printf("fps %.1f, core 0 waited %lu+%lu ms, core 1 drew %lu ms of %lu; xip %lu k accesses %lu k misses\n",
               (double)fps, (unsigned long)(frank_prim_wait_us / 1000), (unsigned long)(frank_prim_frame_wait_us / 1000),
               (unsigned long)(frank_prim_busy_us / 1000),
               (unsigned long)((now - stats_t0) / 1000), (unsigned long)(acc / 1000), (unsigned long)((acc - hit) / 1000));
        frank_prim_wait_us = frank_prim_busy_us = frank_prim_frame_wait_us = 0;
        all_frames = 0;
        stats_t0 = now;
    }
}

/* frames per second since the last call */
float cg_take_fps(void) {
    uint32_t now = time_us_32();
    float fps = (now - fps_t0) ? frames * 1e6f / (float)(now - fps_t0) : 0;
    frames = 0;
    fps_t0 = now;
    return fps;
}

/* ------------------------------------------------------------------ */
/* The console                                                         */
/* ------------------------------------------------------------------ */

extern int cg_input_command(const char *line);

#if CG_USB_CONSOLE
/* "shot": the screen as shown, for tools/console.py shot */
static void shot(void) {
    /* a still copy: the screen changes while it is sent (the boot shell's
     * stars, the game's next frames) */
    static uint8_t pal[768];
    uint8_t *px = malloc(CG_W * CG_H);
    if (!px) {
        printf("shot: no memory\n");
        return;
    }
    memcpy(pal, cg_video_palette_rgb(), sizeof(pal));
    memcpy(px, cg_video_front(), CG_W * CG_H);
    uint32_t crc = crc32_update(0, pal, 768);
    crc = crc32_update(crc, px, CG_W * CG_H);
    char line[48];
    int n = snprintf(line, sizeof(line), "FRAME %d %d\n", CG_W, CG_H);
    cdc_xfer_raw(line, n);
    cdc_xfer_raw(pal, 768);
    cdc_xfer_raw(px, CG_W * CG_H);
    n = snprintf(line, sizeof(line), "END %08lx\n", (unsigned long)crc);
    cdc_xfer_raw(line, n);
    free(px);
}
#endif

static void command(const char *line) {
    if (cg_input_command(line)) return;
#if CG_USB_CONSOLE
    if (cdc_xfer_command(line)) return;
    if (!strncmp(line, "shot", 4)) {
        shot();
        return;
    }
#endif
    if (!strcmp(line, "mem")) {
        cg_heap_report();
        extern int frank_prim_slots(void);
        printf("work snapshots: %d\n", frank_prim_slots());
    } else if (!strcmp(line, "memtypes")) {
        extern void FrankMemDump(const char *title);
        FrankMemDump("now");
    } else if (!strncmp(line, "prof1", 5)) {
        extern void cg_prof_start(int seconds, int core);
        cg_prof_start(line[5] ? atoi(line + 5) : 5, 1);
    } else if (!strncmp(line, "prof", 4)) {
        extern void cg_prof_start(int seconds, int core);
        cg_prof_start(line[4] ? atoi(line + 4) : 5, 0);
    } else if (!strncmp(line, "tone", 4)) {
        extern void cg_sound_tone(int seconds);
        extern uint32_t cg_sound_frames_played(void);
        cg_sound_tone(line[4] ? atoi(line + 4) : 3);
        printf("tone; %lu frames played\n", (unsigned long)cg_sound_frames_played());
    } else if (!strcmp(line, "freeze")) {
        ticks_at_freeze = (uint32_t)(time_us_64() / 1000);
        ticks_frozen = !ticks_frozen;
        printf("clock %s\n", ticks_frozen ? "frozen" : "running");
    } else if (!strncmp(line, "slots", 5)) {
        extern void frank_prim_use_slots(int n);
        frank_prim_use_slots(atoi(line + 5));
        printf("slots %d\n", atoi(line + 5));
    } else if (!strcmp(line, "qclear")) {
        extern int gFrank_queue_clear;
        gFrank_queue_clear = !gFrank_queue_clear;
        printf("qclear %d\n", gFrank_queue_clear);
    } else if (!strcmp(line, "overlap")) {
        extern int gFrank_overlap;
        gFrank_overlap = !gFrank_overlap;
        printf("overlap %d\n", gFrank_overlap);
    } else if (!strcmp(line, "zptsub")) {
        extern int frank_zpt_sub, c0_frank_zpt_sub;
        frank_zpt_sub = c0_frank_zpt_sub = !frank_zpt_sub;
        printf("zptsub %d\n", frank_zpt_sub);
    } else if (!strcmp(line, "smokeq")) {
        extern int gFrank_smoke_queue;
        gFrank_smoke_queue = !gFrank_smoke_queue;
        printf("smokeq %d\n", gFrank_smoke_queue);
    } else if (!strcmp(line, "pedsubs")) {
        extern int gFrank_ped_subs;
        gFrank_ped_subs = !gFrank_ped_subs;
        printf("pedsubs %d (1: the low-memory pedestrian substitutions as the game applies them, from the next race)\n", gFrank_ped_subs);
    } else if (!strncmp(line, "cheat", 5)) {
        extern float frank_persp_cutoff, c0_frank_persp_cutoff;
        frank_persp_cutoff = c0_frank_persp_cutoff = (float)atof(line + 5);
        printf("perspective cutoff %d\n", (int)frank_persp_cutoff);
    } else if (!strcmp(line, "stack")) {
        extern unsigned cg_stack_used(void);
        extern uint32_t __StackLimit[], __StackTop[];
        printf("main stack: %u bytes used of %u\n", cg_stack_used(), (unsigned)((uintptr_t)__StackTop - (uintptr_t)__StackLimit));
    } else if (!strncmp(line, "vsync", 5)) {
        extern bool cg_vsync;
        cg_vsync = atoi(line + 5) != 0;
        printf("vsync %d\n", cg_vsync);
    } else if (!strcmp(line, "c0help")) {
        extern int frank_prim_c0_enabled;
        frank_prim_c0_enabled = !frank_prim_c0_enabled;
        printf("core 0 draws: %d\n", frank_prim_c0_enabled);
    } else if (!strcmp(line, "noraster")) {
        extern volatile int frank_prim_skip;
        frank_prim_skip = !frank_prim_skip;
        printf("raster %s\n", frank_prim_skip ? "off" : "on");
    } else if (!strcmp(line, "fps")) {
        printf("fps %.1f\n", (double)cg_take_fps());
    } else if (!strcmp(line, "xip")) {
        printf("xip: %lu accesses, %lu hits\n", (unsigned long)xip_ctrl_hw->ctr_acc,
               (unsigned long)xip_ctrl_hw->ctr_hit);
    } else {
        printf("unknown command: %s\n", line);
    }
}

/* "prof N" / "prof1 N": ours (cg_prof.c, 1 kHz, tools/prof.py), in place
 * of frank-sdk's of the same name */
static void cmd_prof(const char *args) {
    extern void cg_prof_start(int seconds, int core);
    cg_prof_start(args && *args ? atoi(args) : 5, 0);
}
static void cmd_prof1(const char *args) {
    extern void cg_prof_start(int seconds, int core);
    cg_prof_start(args && *args ? atoi(args) : 5, 1);
}

void cg_console_init(void) {
    frank_console_add("prof", cmd_prof, "[s] sample core 0 at 1 kHz (tools/prof.py)");
    frank_console_add("prof1", cmd_prof1, "[s] sample core 1 at 1 kHz (tools/prof.py)");
}

/* frank-sdk's console: its magic strings (~BOOT~, ~RST~) and commands,
 * then ours; the watchdog fed */
void cg_console_poll(void) {
    frank_watchdog_feed();
    platform_console_poll(command);
}

/* ------------------------------------------------------------------ */
/* The end                                                             */
/* ------------------------------------------------------------------ */

void __attribute__((noreturn)) cg_halt(const char *msg) {
    if (msg && *msg) cg_con_error("%s\n", msg);
    /* drain the keys held while the error came, then wait for a new one */
    sleep_ms(300);
    frank_key_t ev;
    platform_usb_poll();
    while (frank_input_key(&ev))
        ;
    while (1) {
        platform_usb_poll();
        while (frank_input_key(&ev))
            if (ev.down) platform_reboot(false);
        cg_console_poll();
        sleep_ms(1);
    }
}

/* exit(): the game quit (PDShutdownSystem) or gave up (PDFatalError) */
void __attribute__((noreturn)) _exit(int status) {
    printf("exit(%d)\n", status);
    if (status == 0) platform_reboot(false);
    cg_shell_error("THE GAME STOPPED", "Press any key to restart");
    cg_halt("");
}

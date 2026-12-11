/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Core 0: the game (dethrace: game logic, BRender's geometry, S3), USB
 * host, SD card. Core 1: the video output's interrupt (frank-sdk's video:
 * HDMI, VGA or composite), BRender's rasteriser (pentprim/frank_queue.c)
 * and the sound mix.
 *
 * SD card: the game's folder as /carma (the one with DATA/ in it: the
 * Carmageddon demo, the full game or the Splat Pack), optional
 * /carma/args.txt (extra command line words, e.g. "-nosound") and
 * /carma/dethrace.ini (dethrace's settings).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "cg_platform.h"
#include "ff.h"
#include "frank/platform.h"
#include "frank/psram.h"
#include "hardware/clocks.h"
#include "pico/stdlib.h"
#include "frank_queue.h"

#define MAX_ARGS 24

extern int dethrace_main(int argc, char* argv[]);

static void wait_for_sd(void) {
    if (platform_mount_sd() == FR_OK) return;
    cg_shell_error("NO SD CARD", "Waiting for the card...");
    cg_con_printf("Insert a FAT32 or exFAT SD card with the game's folder:\n\n");
    cg_con_highlight("  " CG_BASEDIR "/DATA/GENERAL.TXT ...\n");
    while (platform_mount_sd() != FR_OK) {
        for (int i = 0; i < 100; i++) {
            cg_console_poll();
            sleep_ms(10);
        }
    }
    cg_shell_welcome();
}

/* the game found: the release, as the harness tells them apart
 * (Harness_DetectGameMode: the race files) */
static const char *game_name(void) {
    struct stat st;
    if (!stat(CG_BASEDIR "/DATA/RACES/CASTLE.TXT", &st))
        return !stat(CG_BASEDIR "/DATA/RACES/CASTLE2.TXT", &st) ? "the Splat Pack" : "a Splat Pack demo";
    if (!stat(CG_BASEDIR "/DATA/RACES/CITYB3.TXT", &st) && stat(CG_BASEDIR "/DATA/RACES/CITYA1.TXT", &st))
        return "the Carmageddon demo";
    return "Carmageddon";
}

/* argv: the defaults, then the words of /carma/args.txt */
static int build_args(char **argv) {
    static char text[512];
    int argc = 0;
    argv[argc++] = CG_BASEDIR "/dethrace";
    argv[argc++] = "-nocutscenes"; /* no Smacker video yet */
    argv[argc++] = "-lomem";       /* the 8 MB DOS mode: the full detail does not fit the PSRAM */
    FILE *f = fopen(CG_BASEDIR "/args.txt", "r");
    if (f) {
        size_t n = fread(text, 1, sizeof(text) - 1, f);
        fclose(f);
        text[n] = 0;
        int first = argc;
        for (char *p = strtok(text, " \t\r\n"); p && argc < MAX_ARGS - 1; p = strtok(NULL, " \t\r\n")) {
            if (!strcmp(p, "-hdmisound")) { cg_hdmi_sound = true; continue; }   /* the board's, not dethrace's */
            argv[argc++] = p;
        }
        cg_con_printf("args.txt: %d words\n", argc - first);
    }
    argv[argc] = NULL;
    return argc;
}

/* the main stack's deepest use so far ("~C stack~"): painted at boot */
extern uint32_t __StackLimit[], __StackTop[];
static void paint_stack(void) {
    uint32_t *sp;
    __asm volatile("mov %0, sp" : "=r"(sp));
    for (uint32_t *p = __StackLimit; p < sp - 64; p++) *p = 0x5a5a5a5au;
}

unsigned cg_stack_used(void) {
    uint32_t *p = __StackLimit;
    while (p < __StackTop && *p == 0x5a5a5a5au) p++;
    return (unsigned)((uintptr_t)__StackTop - (uintptr_t)p);
}

int main(void) {
    paint_stack();
    platform_init_clocks(); /* frank_init: clocks, PSRAM, the heap, the console */
    cg_console_init();

    cg_video_init();
    frank_launch_core1(cg_core1_main); /* the output, the rasteriser, the sound */

    cg_shell_welcome();
    cg_heap_report();
    /* the board's name up to its note in brackets: one line */
    static const char board[] = CG_BOARD_NAME;
    const char *paren = strstr(board, " (");
    cg_con_printf("frank-carma %s on %.*s\n", CG_VERSION, paren ? (int)(paren - board) : (int)strlen(board), board);
    cg_con_printf("CPU %lu MHz, PSRAM %u KB\n", (unsigned long)(clock_get_hz(clk_sys) / 1000000),
                  (unsigned)(frank_psram_size() >> 10));

    platform_init_usb();
    wait_for_sd();

    struct stat st;
    if (stat(CG_BASEDIR "/DATA/GENERAL.TXT", &st)) {
        cg_shell_error("NO GAME DATA", "Press any key to restart");
        cg_con_printf("No " CG_BASEDIR "/DATA/GENERAL.TXT on the SD card. Copy the folder of Carmageddon "
                      "(or its demo) there, the one with DATA in it:\n\n");
        cg_con_highlight("  " CG_BASEDIR "/DATA/...\n");
        cg_halt("");
    }

    cg_con_printf("SD card: %s in " CG_BASEDIR "\n", game_name());
    if (!stat(CG_BASEDIR "/MUSIC/Track02.wav", &st)) cg_con_printf("CD music: " CG_BASEDIR "/MUSIC\n");

    /* the harness looks for the game here (Harness_DetectAndSetWorkingDirectory) */
    setenv("DETHRACE_ROOT_DIR", CG_BASEDIR, 1);

    static char *argv[MAX_ARGS];
    int argc = build_args(argv);
    cg_con_highlight("Starting Carmageddon...\n");
    cg_shell_end(2000);
    cg_take_fps();
    FrankPrimEnable(1); /* the rasteriser on core 1 */
    int r = dethrace_main(argc, argv);
    printf("dethrace_main returned %d\n", r);
    exit(r);
}

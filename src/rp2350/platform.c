/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The board's side of the port, on frank-sdk: its constructor brings the
 * voltage, the flash timing, the clock and the PSRAM up (once, at the final
 * clock), copies .psram_data and zeroes .psram_bss before any C++
 * constructor, and starts the heap; its boot guard, crash capture,
 * watchdog, console protocol ("~BOOT~", "~RST~", "~C line~"), reboot,
 * microSD and USB input are what these calls are now. The names are the
 * port's own, so the rest of it is unchanged.
 */

#include "platform.h"

#include <stdio.h>

#include "frank/input.h"
#include "frank/platform.h"
#include "frank/psram.h"
#include "frank/storage.h"
#include "hardware/clocks.h"

void __attribute__((noreturn)) platform_reboot(bool bootsel) {
    printf("REBOOT%s from %p\n", bootsel ? " (BOOTSEL)" : "", __builtin_return_address(0));
    frank_reboot_clean(bootsel); /* core 1 stopped, the PSRAM out of QPI mode first */
}

uint32_t platform_init_clocks(void) {
    frank_init("frank-carma", CG_VERSION);
    return clock_get_hz(clk_sys);
}

/* frank_init() brought the PSRAM up and reported the previous boot's crash */
unsigned platform_init_psram(void) { return frank_psram_cs(); }
void platform_report_previous_crash(void) {}

void platform_init_usb(void) { frank_input_init(); }
void platform_usb_poll(void) { frank_input_poll(); }

int platform_mount_sd(void) { return frank_sd_mount(); }

void platform_cyccnt_enable(void) { frank_cyccnt_enable(); }

/* the heap: frank-sdk's (FRANK_SRAM_SMALL=0: every malloc in PSRAM) */
void cg_heap_report(void) { frank_heap_report(); }
void *cg_sram_malloc(size_t n) { return frank_sram_malloc(n); }

/* the console: frank-sdk's protocol; a "~C line~" that is not one of its own
 * commands goes to on_cmd, on the game thread */
void platform_console_poll(void (*on_cmd)(const char *line)) {
    frank_console_poll(NULL, on_cmd);
}

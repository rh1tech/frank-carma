/*
 * frank-carma — Carmageddon for RP2350 (from frank-castle)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* Board bring-up shared by the diag and game firmware. */

#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdbool.h>
#include <stdint.h>

/* frank-sdk's bring-up (frank_init). Returns the clock in Hz. */
uint32_t platform_init_clocks(void);

/* The PSRAM's chip select (frank_init brought it, its sections and the
 * heap up). */
unsigned platform_init_psram(void);

/* frank-sdk's input: USB host (native or PIO-USB), PS/2, NES pads. */
void platform_init_usb(void);

/* Mount the SD card. Returns the FatFs result (0 = FR_OK). */
int platform_mount_sd(void);

/* frank_init() reports the previous boot's crash itself. */
void platform_report_previous_crash(void);

/* DWT cycle counter, for profiling. */
void platform_cyccnt_enable(void);
static inline uint32_t platform_cyccnt(void) {
    return *(volatile uint32_t *)0xE0001004;
}

void __attribute__((noreturn)) platform_reboot(bool bootsel);
/* the console (frank-sdk's protocol): "~C line~" commands that are not
 * frank-sdk's own go to on_cmd */
void platform_console_poll(void (*on_cmd)(const char *line));
void platform_usb_poll(void);

#endif /* PLATFORM_H */

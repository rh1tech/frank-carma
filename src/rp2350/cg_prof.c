/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * PC-sampling profiler for core 0 ("~C prof SECONDS~" on the console).
 * A TIMER1 alarm interrupts core 0 at 1 kHz and the naked handler takes the
 * interrupted PC from the exception frame (after frank-castle's profiler).
 * When done the samples are sorted and printed as a histogram of
 * addresses ("PROF <addr> <count>"); tools/prof.py maps the buckets to
 * functions. On the USB CDC console the lines go out waiting for room
 * (printf drops what does not fit).
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "hardware/irq.h"
#include "hardware/structs/timer.h"
#include "pico/stdlib.h"
#include "cg_platform.h"
#if CG_USB_CONSOLE
#include "cdc_xfer.h"
#endif

#define PROF_HZ   1000
#define PROF_MAX  8192 /* 32 KB: 8 s */
#define BUCKET    0 /* exact; bit 0 tags the callers of memcpy/memset */

static uint32_t samples[PROF_MAX] __attribute__((section(".psram_bss.prof")));
static volatile uint32_t nsamples, want;
static volatile bool running;
static bool installed;
/* the alarm of TIMER1 that interrupts the sampled core: 2 for core 0, 1 for
 * core 1 (TIMER1_IRQ_1 is enabled on core 1, by core 1). Alarm 0 is
 * frank-sdk's stall watcher, 3 its PIO-USB keepalive. */
static volatile int prof_alarm;
static volatile bool core1_request;

extern char memcpy[], memset[], strcmp[];

/* a sample in memcpy or memset is charged to its caller (LR), tagged by
 * bit 0 (tools/prof.py shows it as "memcpy/memset from ...") */
void __not_in_flash_func(cg_prof_record)(uint32_t pc, uint32_t lr) {
    timer_hw_t *t = timer1_hw;
    int a = prof_alarm;
    t->intr = 1u << a;
    if (!running) return;
    t->alarm[a] = t->timerawl + 1000000 / PROF_HZ;
    if (pc - (uint32_t)(uintptr_t)memcpy < 0x100 || pc - (uint32_t)(uintptr_t)memset < 0x100 ||
        pc - (uint32_t)(uintptr_t)strcmp < 0x100)
        pc = (lr & ~1u) | 1u;
    samples[nsamples++] = pc;
    if (nsamples >= want) {
        running = false;
        t->inte &= ~(1u << a);
    }
}

/* exception frame: r0 r1 r2 r3 r12 lr pc xpsr */
void __attribute__((naked)) __not_in_flash_func(cg_prof_isr)(void) {
    __asm volatile(
        "tst lr, #4\n"
        "ite eq\n"
        "mrseq r0, msp\n"
        "mrsne r0, psp\n"
        "ldr r1, [r0, #20]\n"
        "ldr r0, [r0, #24]\n"
        "b cg_prof_record\n");
}

/* "prof N": core 0; "prof1 N": core 1 (armed from core 1's loop) */
void cg_prof_start(int seconds, int core) {
    if (running) return;
    if (seconds < 1) seconds = 1;
    uint32_t n = (uint32_t)seconds * PROF_HZ;
    want = n > PROF_MAX ? PROF_MAX : n;
    nsamples = 0;
    if (core) {
        prof_alarm = 1;
        core1_request = true;
        printf("prof: sampling core 1, %lu ticks\n", (unsigned long)want);
        return;
    }
    timer_hw_t *t = timer1_hw;
    prof_alarm = 2;
    if (!installed) {
        irq_set_exclusive_handler(TIMER1_IRQ_2, cg_prof_isr);
        irq_set_priority(TIMER1_IRQ_2, 0x40);
        irq_set_enabled(TIMER1_IRQ_2, true);
        installed = true;
    }
    running = true;
    t->inte |= 1u << 2;
    t->alarm[2] = t->timerawl + 1000;
    printf("prof: sampling %lu ticks\n", (unsigned long)want);
}

/* core 1's loop: start a "prof1" run there */
void __not_in_flash_func(cg_prof_core1_poll)(void) {
    static bool installed1;
    if (!core1_request) return;
    core1_request = false;
    timer_hw_t *t = timer1_hw;
    if (!installed1) {
        irq_set_exclusive_handler(TIMER1_IRQ_1, cg_prof_isr);
        irq_set_priority(TIMER1_IRQ_1, 0x40);
        irq_set_enabled(TIMER1_IRQ_1, true);
        installed1 = true;
    }
    running = true;
    t->inte |= 2u;
    t->alarm[1] = t->timerawl + 1000;
}

static void out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void out(const char *fmt, ...) {
    char line[64];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
#if CG_USB_CONSOLE
    cdc_xfer_raw(line, n < (int)sizeof(line) ? n : (int)sizeof(line) - 1);
#else
    (void)n;
    printf("%s", line);
#endif
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

/* called by the game loop: prints the histogram once the samples are in */
void cg_prof_poll(void) {
    static bool printed = true;
    if (running) {
        printed = false;
        return;
    }
    if (printed || !nsamples) return;
    printed = true;
    uint32_t n = nsamples;
    for (uint32_t i = 0; i < n; i++) samples[i] >>= BUCKET;
    qsort(samples, n, sizeof(samples[0]), cmp_u32);
    out("PROFBEGIN %lu %d\n", (unsigned long)n, 1 << BUCKET);
    for (uint32_t i = 0; i < n;) {
        uint32_t j = i;
        while (j < n && samples[j] == samples[i]) j++;
        if (j - i >= 2) out("PROF %08lx %lu\n", (unsigned long)(samples[i] << BUCKET), (unsigned long)(j - i));
        i = j;
    }
    out("PROFEND\n");
}

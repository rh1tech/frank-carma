/*
 * frank-carma — Carmageddon for RP2350 (from frank-war2)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>, https://rh1.tech
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version. It is distributed WITHOUT ANY WARRANTY; see the LICENSE
 * file for details.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Files over the USB CDC console (tools/console.py get / put), raw bytes
 * straight to the stdio_usb driver (no CR/LF translation):
 *   get PATH        -> "FILE <size>\n", <size> raw bytes, "END <crc32>\n"
 *   put PATH SIZE   -> "READY\n", the host sends SIZE raw bytes,
 *                      -> "OK <crc32>\n" (or "ERR ...\n")
 * The SD card is FatFs: paths are as FatFs sees them ("/carma/DATA/x").
 */

#include "cdc_xfer.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ff.h"
#include "pico/stdio/driver.h"
#include "pico/stdio_usb.h"
#include "pico/stdlib.h"
#include "hardware/watchdog.h"
#include "tusb.h"

static uint32_t crc_table[256] __attribute__((section(".psram_bss.xfer")));

uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t n) {
    if (!crc_table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            crc_table[i] = c;
        }
    crc = ~crc;
    while (n--) crc = crc_table[(crc ^ *p++) & 0xff] ^ (crc >> 8);
    return ~crc;
}

/* every byte out, waiting for room (stdio drops what does not fit when its timeout is 0) */
void cdc_xfer_raw(const void *buf, int len) {
    const uint8_t *p = buf;
    uint32_t t0 = time_us_32();
    while (len > 0 && tud_cdc_connected()) {
        uint32_t room = tud_cdc_write_available();
        if (!room) {
            tud_cdc_write_flush();
            if (time_us_32() - t0 > 2000000) return; /* the host went away */
            sleep_us(50);
            continue;
        }
        uint32_t n = tud_cdc_write(p, (uint32_t)len < room ? (uint32_t)len : room);
        p += n, len -= (int)n, t0 = time_us_32();
    }
    tud_cdc_write_flush();
}

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
    char line[96];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    cdc_xfer_raw(line, n < (int)sizeof(line) ? n : (int)sizeof(line) - 1);
}

static uint8_t buf[32768] __attribute__((section(".psram_bss.xfer"))); /* SRAM is short */

int cdc_xfer_get(const char *path) {
    static FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK) {
        say("ERR open %s\n", path);
        return -1;
    }
    uint32_t size = (uint32_t)f_size(&f), crc = 0, sent = 0;
    say("FILE %lu\n", (unsigned long)size);
    while (sent < size) {
        UINT got = 0;
        if (f_read(&f, buf, sizeof(buf), &got) != FR_OK || !got) break;
        crc = crc32_update(crc, buf, got);
        cdc_xfer_raw(buf, (int)got);
        watchdog_update();
        sent += got;
    }
    f_close(&f);
    if (sent < size) {
        /* pad so the host's byte count stays in step, then report */
        memset(buf, 0, sizeof(buf));
        while (sent < size) {
            uint32_t n = size - sent < sizeof(buf) ? size - sent : sizeof(buf);
            cdc_xfer_raw(buf, (int)n);
            sent += n;
        }
        say("\nERR read\n");
        return -1;
    }
    say("END %08lx\n", (unsigned long)crc);
    return 0;
}

int cdc_xfer_put(const char *path, uint32_t size) {
    static FIL f;
    if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
        say("ERR create %s\n", path);
        return -1;
    }
    say("READY\n");
    uint32_t got = 0, crc = 0;
    uint64_t last = time_us_64();
    int err = 0;
    uint32_t fill = 0; /* bytes in buf: the card is written a full buffer at a time */
    while (got < size) {
        uint32_t want = size - got < sizeof(buf) - fill ? size - got : sizeof(buf) - fill;
        watchdog_update();
        int n = stdio_usb.in_chars((char *)buf + fill, (int)want);
        if (n <= 0) {
            if (time_us_64() - last > 5000000) break; /* the host went away */
            continue;
        }
        last = time_us_64();
        crc = crc32_update(crc, buf + fill, (size_t)n);
        fill += (uint32_t)n;
        got += (uint32_t)n;
        if (fill == sizeof(buf) || got == size) {
            UINT wr = 0;
            if (!err && (f_write(&f, buf, (UINT)fill, &wr) != FR_OK || wr != (UINT)fill)) err = 1;
            fill = 0;
        }
    }
    f_close(&f);
    if (got < size)
        say("ERR timeout at %lu\n", (unsigned long)got);
    else if (err)
        say("ERR write\n");
    else
        say("OK %08lx\n", (unsigned long)crc);
    return (got < size || err) ? -1 : 0;
}

/* "get PATH" / "put PATH SIZE" / "ls PATH"; returns 1 if the line was one */
int cdc_xfer_command(const char *line) {
    char path[128];
    unsigned long size;
    if (sscanf(line, "get %127s", path) == 1) {
        cdc_xfer_get(path);
        return 1;
    }
    if (sscanf(line, "put %127s %lu", path, &size) == 2) {
        cdc_xfer_put(path, (uint32_t)size);
        return 1;
    }
    if (sscanf(line, "ls %127s", path) == 1) {
        FFDIR dir;
        FILINFO fi;
        if (f_opendir(&dir, path) != FR_OK) {
            printf("ERR no %s\n", path);
            return 1;
        }
        while (f_readdir(&dir, &fi) == FR_OK && fi.fname[0])
            printf("%c %10lu %s\n", (fi.fattrib & AM_DIR) ? 'd' : '-', (unsigned long)fi.fsize, fi.fname);
        f_closedir(&dir);
        printf("OK\n");
        return 1;
    }
    if (sscanf(line, "rm %127s", path) == 1) {
        FRESULT r = f_unlink(path);
        printf(r == FR_OK ? "OK\n" : "ERR %d\n", r);
        return 1;
    }
    if (sscanf(line, "mkdir %127s", path) == 1) {
        FRESULT r = f_mkdir(path);
        printf(r == FR_OK || r == FR_EXIST ? "OK\n" : "ERR %d\n", r);
        return 1;
    }
    return 0;
}


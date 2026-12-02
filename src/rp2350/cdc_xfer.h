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

/* Files over the USB CDC console (USB_HID=OFF builds), see cdc_xfer.c. */

#ifndef CDC_XFER_H
#define CDC_XFER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int cdc_xfer_get(const char *path);
int cdc_xfer_put(const char *path, uint32_t size);
/* "get PATH", "put PATH SIZE", "ls PATH", "mkdir PATH", "rm PATH": 1 if handled */
int cdc_xfer_command(const char *line);
/* raw bytes out, waiting for room; the CRC-32 of tools/console.py */
void cdc_xfer_raw(const void *buf, int len);
uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* CDC_XFER_H */

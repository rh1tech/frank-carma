/*
 * frank-carma — Carmageddon for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Float to double, for BRender's triangle setup (pentprim's x87 emulation
 * keeps its stack in doubles and loads floats onto it): libgcc's
 * __extendsfdf2 is general and slow, and it was 13% of core 1's time. The
 * normal numbers, zeros, infinities and NaNs are a few shifts; only
 * denormals go to libgcc. In SRAM: it is called per vertex component.
 */

#include <stdint.h>

#include "pico.h"

double __real___aeabi_f2d(float f);

double __not_in_flash_func(__wrap___aeabi_f2d)(float f) {
    union {
        float f;
        uint32_t u;
    } in = {f};
    uint32_t s = in.u & 0x80000000u, a = in.u & 0x7fffffffu;
    uint32_t hi, lo;
    if (a - 0x00800000u < 0x7f000000u) { /* normal: rebias the exponent (1023 - 127 = 896) */
        hi = s | ((a >> 3) + (896u << 20));
        lo = a << 29;
    } else if (a == 0) {
        hi = s;
        lo = 0;
    } else if (a >= 0x7f800000u) { /* infinity, NaN */
        hi = s | 0x7ff00000u | ((a & 0x7fffffu) >> 3);
        lo = a << 29;
    } else {
        return __real___aeabi_f2d(f);
    }
    union {
        uint64_t u;
        double d;
    } out = {(uint64_t)hi << 32 | lo};
    return out.d;
}

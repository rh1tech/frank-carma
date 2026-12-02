#!/bin/bash
# frank-carma — Carmageddon for RP2350
# https://github.com/rh1tech/frank-carma
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>, https://rh1.tech
#
# This program is free software: you can redistribute it and/or modify it
# under the terms of the GNU General Public License as published by the Free
# Software Foundation, either version 3 of the License, or (at your option)
# any later version. It is distributed WITHOUT ANY WARRANTY; see the LICENSE
# file for details.
#
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Carmageddon for RP2350
#
# Flash a firmware with picotool, with nobody at the board (frank-ecat's
# flash.sh): a running frank-carma (a bench build) is sent "~BOOT~" on
# its USB CDC console and reboots into BOOTSEL; then the image is loaded,
# verified and started.
#
# Usage: ./flash.sh [build dir | UF2]   (default build/m2: the image in it,
#        <board>_frank-carma_<output>_<MHz>.uf2)
# Environment: CONSOLE=/dev/cu.usbmodemXXXX (default: the board's CDC ports)

set -u
cd "$(dirname "$0")"
ARG=${1:-${BUILD_DIR:-build/m2}}
if [ -f "$ARG" ]; then UF2=$ARG; else UF2=$(ls "$ARG"/*_frank-carma_*.uf2 2>/dev/null | head -1); fi
[ -n "$UF2" ] && [ -f "$UF2" ] || { echo "no image in $ARG: run ./build.sh" >&2; exit 1; }

# "info" fails on a half-written image too, so the device answering is what counts
in_bootsel() { ! timeout 5 picotool info 2>&1 | grep -q "No accessible RP"; }

if ! in_bootsel; then
    ports=${CONSOLE:-$(python3 -c "import serial.tools.list_ports as l; print(' '.join(p.device for p in l.comports() if p.vid == 0x2E8A and p.pid != 0x000C))")}
    for port in $ports; do
        [ -e "$port" ] || continue
        timeout 3 python3 -c "import serial,time,sys; s=serial.Serial(sys.argv[1],115200,timeout=0.2); s.write(b'~BOOT~'); s.flush(); time.sleep(1.0)" "$port" 2>/dev/null
    done
    echo "waiting for BOOTSEL..."
    for _ in $(seq 1 60); do in_bootsel && break; sleep 2; done
fi
in_bootsel || { echo "the board is not in BOOTSEL" >&2; exit 1; }
timeout 240 picotool load -v -x "$UF2" 2>&1 | tr '\r' '\n' | grep -v "^Loading\|^Verifying\|^$" | tail -3

#!/bin/bash
# frank-carma — from a fresh boot to the first race of a new game
# (Max Damage, normal skill), over the USB CDC console; then the steps
# given (tools/play.py), e.g.: tools/race.sh down 52 wait 5 cmd "prof 5" wait 9
# SPDX-License-Identifier: GPL-3.0-or-later
cd "$(dirname "$0")/.."
for _ in $(seq 1 30); do python3 tools/console.py ports 2>/dev/null | grep -q cdc && break; sleep 1; done
exec python3 tools/play.py wait 8 tap 28 wait 3 tap 28 wait 3 tap 28 wait 3 tap 28 wait 4 tap 28 wait 4 tap 28 wait 24 "$@"

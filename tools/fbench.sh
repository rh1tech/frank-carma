#!/bin/bash
# frank-carma — a repeatable benchmark: a fresh boot into the first
# race, the game's clock frozen 3 s in ("~C freeze~": the scene stays still,
# it is drawn on), the frame rate over 10 s. BENCH_PRE: console steps
# before (e.g. 'cmd c0help'). Usage: tools/fbench.sh [LOG]
# SPDX-License-Identifier: GPL-3.0-or-later
cd "$(dirname "$0")/.."
LOG=${1:-build/fbench.log}
python3 tools/console.py raw "~RST~" 1 >/dev/null 2>&1
for _ in $(seq 1 60); do python3 tools/console.py ports 2>/dev/null | grep -q cdc || break; sleep 0.5; done
tools/race.sh ${BENCH_PRE:-} wait 3 cmd freeze wait 2 cmd fps wait 10 cmd fps > "$LOG" 2>&1
tr -d "\r" < "$LOG" | grep -E "^fps [0-9.]+$" | tail -1 | sed 's/^fps /frozen scene: /; s/$/ fps/'

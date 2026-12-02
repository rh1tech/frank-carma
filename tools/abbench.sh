#!/bin/bash
# frank-carma — A/B on one frozen scene: a fresh boot into the first
# race, the clock frozen 3 s in, the frame rate over 8 s; then the console
# command given (a switch, e.g. "c0help", "vsync0"), the frame rate again.
# Usage: tools/abbench.sh COMMAND [LOG]
# SPDX-License-Identifier: GPL-3.0-or-later
cd "$(dirname "$0")/.."
CMD=$1
LOG=${2:-build/abbench.log}
python3 tools/console.py raw "~RST~" 1 >/dev/null 2>&1
for _ in $(seq 1 60); do python3 tools/console.py ports 2>/dev/null | grep -q cdc || break; sleep 0.5; done
tools/race.sh wait 3 cmd freeze wait 2 cmd fps wait 8 cmd fps cmd "$CMD" wait 2 cmd fps wait 8 cmd fps > "$LOG" 2>&1
tr -d "\r" < "$LOG" | grep -E "^fps [0-9.]+$" | awk 'NR==2 {a=$2} NR==4 {b=$2} END {printf "before: %s fps, after \"%s\": %s fps\n", a, "'"$CMD"'", b}'

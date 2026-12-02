#!/bin/bash
# frank-carma — a rough benchmark: a fresh boot into the first race
# (tools/race.sh, with /carma/args.txt "--demo-timeout=0" on the card for the
# demo's data), 15 s at the start line, 15 s driving (up held); the average
# of the 5-second fps lines of each part. Usage: tools/bench.sh [LOG]
# SPDX-License-Identifier: GPL-3.0-or-later
cd "$(dirname "$0")/.."
LOG=${1:-build/bench.log}
RUNS=${RUNS:-1}
if [ "$RUNS" -gt 1 ]; then
    # the average of RUNS runs (the races differ: the opponents, the crashes)
    for i in $(seq 1 "$RUNS"); do RUNS=1 "$0" "${LOG%.log}.$i.log"; done | tee /dev/stderr | python3 -c "
import re, sys
r = [tuple(map(float, re.findall(r'([0-9.]+) fps', l))) for l in sys.stdin if 'idle' in l]
r = [x for x in r if len(x) == 2]
print('average of %d: idle %.1f fps, driving %.1f fps' % (len(r), sum(x[0] for x in r) / len(r), sum(x[1] for x in r) / len(r)))
"
    exit
fi
python3 tools/console.py raw "~RST~" 1 >/dev/null 2>&1
# the game takes the command between frames: wait for the port to go
for _ in $(seq 1 60); do python3 tools/console.py ports 2>/dev/null | grep -q cdc || break; sleep 0.5; done
tools/race.sh ${BENCH_PRE:-} cmd "fps" wait 16 cmd "fps" down 52 wait 16 cmd "fps" up 52 > "$LOG" 2>&1
# the "fps N" answers to the commands: the average since the last one
python3 - "$LOG" <<'PY'
import re, sys
v = [float(m) for m in re.findall(r"^fps ([0-9.]+)$", open(sys.argv[1]).read(), re.M)]
if len(v) >= 3:
    print("idle %.1f fps, driving %.1f fps" % (v[1], v[2]))
else:
    print("no result:", v)
PY

#!/usr/bin/env bash
#
# frank-carma — Carmageddon for RP2350
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# https://github.com/rh1tech/frank-carma
# SPDX-License-Identifier: GPL-3.0-or-later
#
# release.sh — the release firmware, every board and output (build.sh hid:
# USB is the keyboard/mouse/gamepad host).
#
# Usage: ./release.sh [VERSION]   VERSION "A.BB" (default: version.txt, as it is)
# Output: release/<board>_frank-carma_<output>_<MHz>_A_BB.uf2 for
#   HDMI:      M1 M2 NA NB FZ FN Z0 PC AF OL (not TW: frank-sdk marks the
#              UKTailwind unstable, it does not run 504 MHz)
#   each at 504 and 252 MHz (composite 504 only); no 378 MHz images
#   VGA:       M1 M2 PC (HSTX where the board has it), M2 on PIO (vgapio)
#   composite: M2
#   DVI:       every board (frank-sdk's murm: plain DVI over PIO on the HDMI
#              port, for older DVI monitors; no HDMI sound)
# No game data is included: the player copies the game's folder (the one
# with DATA in it) to the SD card as /carma.
#
set -euo pipefail
cd "$(dirname "$0")"
if [ -n "${1:-}" ]; then
    MAJOR=${1%%.*}
    MINOR=$((10#${1#*.}))
    echo "$MAJOR $MINOR" > version.txt
fi
read -r MAJOR MINOR < version.txt
VER=$(printf "%d_%02d" "$MAJOR" "$MINOR")
VARIANTS=(
    "M1" "M2" "NA" "NB" "FZ" "FN" "Z0" "PC" "AF" "OL"
    "M1 -DFRANK_VIDEO_OUT=vga"
    "M2 -DFRANK_VIDEO_OUT=vga"
    "PC -DFRANK_VIDEO_OUT=vga"
    "M2 -DFRANK_VIDEO_OUT=vga -DFRANK_VGA_BACKEND=pio"
    "M2 -DFRANK_VIDEO_OUT=composite"
)
for b in M1 M2 NA NB FZ FN Z0 PC AF OL; do VARIANTS+=("$b -DFRANK_HDMI_BACKEND=murm"); done
# every one of them at 252 MHz too, but composite (504 MHz only)
for v in "${VARIANTS[@]}"; do
    case "$v" in *composite*) ;; *) VARIANTS+=("$v -DCG_MHZ=252") ;; esac
done
mkdir -p release
rm -f release/*_frank-carma_*_"$VER".uf2
for v in "${VARIANTS[@]}"; do
    set -- $v
    b=$(echo "$1" | tr A-Z a-z)
    shift
    dir=build/$b-hid
    for a in "$@"; do dir=$dir-$(echo "${a#*=}" | tr A-Z a-z); done
    echo "== $b $*"
    CLEAN=1 ./build.sh "$b" hid "$@" | tail -1
    uf2=$(ls "$dir"/"${b}"_frank-carma_*.uf2 | head -1)
    out=release/$(basename "${uf2%.uf2}")_$VER.uf2
    cp "$uf2" "$out"
    echo "   $out"
done
ls -la release/*_"$VER".uf2

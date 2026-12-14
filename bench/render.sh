#!/usr/bin/env bash
# Write the animations in media/, docs/results.md and the table of README.md from the files in results/.
#
# Usage: bench/render.sh <CPU result> <GPU result>, for example: bench/render.sh cpu-cortex-x925 gpu-gb10
# A result is the name of a file in results/ without the suffix .tsv. The two results give the animations.
# The tables use every file in results/.
# Requirements: Python 3 with Pycairo, FFmpeg with libx264, and curl and rsvg-convert for bench/icons.sh.
set -euo pipefail

bench=$(cd "$(dirname "$0")" && pwd)
cpu=${1:?Name the result of the CPU animation, for example cpu-cortex-x925.}
gpu=${2:?Name the result of the GPU animation, for example gpu-gb10.}
if [[ ! -e $bench/../build/icons/fonts.conf ]]; then
    bash "$bench/icons.sh"
fi
python3 "$bench/tables.py" "$cpu" "$gpu"
python3 "$bench/races.py" "$cpu" "$gpu"

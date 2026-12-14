#!/usr/bin/env bash
# Write the animations in media/, docs/results.md and the table of README.md from the files in results/.
#
# Usage: bench/render.sh <result>..., for example: bench/render.sh cpu-cortex-x925 gpu-gb10 rows-cortex-x925
# A result is the name of a file in results/ without the suffix .tsv. Each result gives the animation of its race.
# The tables use every file in results/.
# Requirements: Python 3 with Pycairo, FFmpeg with libx264, and curl and rsvg-convert for bench/icons.sh.
set -euo pipefail

bench=$(cd "$(dirname "$0")" && pwd)
if (( $# == 0 )); then
    echo "Name the result of each animation, for example cpu-cortex-x925 gpu-gb10 rows-cortex-x925." >&2
    exit 1
fi
if [[ ! -e $bench/../build/icons/fonts.conf ]]; then
    bash "$bench/icons.sh"
fi
python3 "$bench/tables.py" "$@"
python3 "$bench/races.py" "$@"

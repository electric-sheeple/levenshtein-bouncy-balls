#!/usr/bin/env bash
# Fetch the marks and the fonts of the animations.
#
# Usage: bench/icons.sh [directory]   The default directory is build/icons in the repository.
# Requirements: curl, rsvg-convert and sha256sum.
# Sources: Devicon at a pinned commit, the alpaka logo of the release 2.1.1,
# and Courier Prime of Google Fonts, checked by sum.
set -euo pipefail

destination=${1:-$(cd "$(dirname "$0")/.." && pwd)/build/icons}
mkdir -p "$destination"
cd "$destination"

devicon=https://raw.githubusercontent.com/devicons/devicon/32fe1d3b3f36ad11f90ab94f7db59738139c2bf6
for name in c cplusplus csharp fortran java llvm python rust zig; do
    curl -fsSL "$devicon/icons/$name/$name-original.svg" | rsvg-convert -w 112 -h 112 -o "$name.png"
done

# The orange letter has two paths. Hide the blue text and keep the layer, so both paths keep their positions.
logo=https://raw.githubusercontent.com/alpaka-group/alpaka/2.1.1/docs/logo/alpaka.svg
curl -fsSL "$logo" | rsvg-convert --stylesheet <(echo '#text856 { display: none; }') \
    --export-id layer1 --height 112 --page-width 112 --page-height 112 --left 10 -o alpaka.png

fonts=https://raw.githubusercontent.com/google/fonts/main/ofl/courierprime
for file in CourierPrime-Regular.ttf CourierPrime-Bold.ttf; do
    curl -fsSL "$fonts/$file" -o "$file"
done
sha256sum --quiet -c <<'SUMS'
72f793376f8e2841656bf21d77a5de010f2929bd6956a22ee848ad0c7eb978af  CourierPrime-Regular.ttf
ff1f38786c849d1c41fa8e447960abdb2bd75fdfb0cfcdeb524fad65a5af3638  CourierPrime-Bold.ttf
SUMS

# bench/races.py points Fontconfig to this file. The renderer then finds the fonts without an installation.
cat > fonts.conf <<'CONFIG'
<fontconfig>
    <include>/etc/fonts/fonts.conf</include>
    <dir prefix="relative">.</dir>
</fontconfig>
CONFIG
echo "The marks and the fonts are in $PWD."

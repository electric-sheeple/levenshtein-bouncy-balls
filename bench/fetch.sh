#!/usr/bin/env bash
# Fetch the third-party sources of the races at their pinned revisions, then check their sums.
#
# Usage: bench/fetch.sh [directory]
# The default directory is third_party/ in the repository. bench/build.sh reads the sources from there.
# Requirements: Bash, Git, curl and sha256sum. The script uses HTTPS without credentials.
# A directory or file that exists already stays. A Git checkout must then be at the pinned commit.
set -euo pipefail

bench=$(cd "$(dirname "$0")" && pwd)
destination=${1:-$bench/../third_party}
mkdir -p "$destination"
cd "$destination"

# Fetch one commit of a Git repository. A failed fetch leaves no directory of that name.
checkout() {
    local directory=$1 url=$2 commit=$3
    if [[ -e $directory ]]; then
        local head
        head=$(git -C "$directory" rev-parse HEAD)
        if [[ $head != "$commit" ]]; then
            echo "$directory is at commit $head. The races use commit $commit." >&2
            exit 1
        fi
        return 0
    fi
    echo "Fetching $url at $commit."
    rm -rf "$directory.part"
    git init -q "$directory.part"
    git -C "$directory.part" fetch -q --depth 1 "$url" "$commit"
    git -C "$directory.part" -c advice.detachedHead=false checkout -q FETCH_HEAD
    mv "$directory.part" "$directory"
}

# Download one file of a gist revision. The URL names the revision.
download() {
    local file=$1 url=$2
    if [[ -e $file ]]; then return 0; fi
    echo "Downloading $url."
    curl -fsSL "$url" -o "$file.part"
    mv "$file.part" "$file"
}

gist=https://gist.githubusercontent.com

# alpaka, and the benchmark with the input and the programs of the two-row race.
checkout alpaka https://github.com/electric-sheeple/alpaka.git 516a0d29be5adca20d86003ec2adaa97cecacaca
checkout languages https://github.com/bddicken/languages.git 48fce55eef1aab3d88cbc969ae0824d6fca31fcc

# The CPU race. eliancode and StringZilla also supply entries of the GPU race.
checkout fast-levenshtein https://github.com/bitemyapp/fast-levenshtein.git 28cfc1ea3b31ac939de82478198a16d855f65a53
checkout eliancode https://github.com/eliancode/levenshtein.git 2150da1d037c110f7dff9b27005dbee7df9013a8
checkout StringZilla https://github.com/ashvardanian/StringZilla.git 71e4ca7a5c6bd88504654bb17799cd408674cccb
checkout rapidfuzz-cpp https://github.com/rapidfuzz/rapidfuzz-cpp.git a8127f1acfd8815b0c8f618bfbd35bacbb1ed9ae
checkout edlib https://github.com/Martinsos/edlib.git ec2310eda1841ab48c14cd3d866778a4f5eb1491
download can1357.cpp \
    "$gist/can1357/e3ed79b1e56221e1588f693117c8c3c9/raw/e0ee2081299ee3ba486e0239f078d4aa9ae0a866/levenshtein_vec.cpp"
download nekrolm-unsafe.rs \
    "$gist/Nekrolm/1186cc82c8dadb43bfa54c796246dc61/raw/cd6464e507aea87868cfe41e56b9833ee7398917/unsafe.rs"
download juliascript.ll \
    "$gist/julia-script/8b600f17e5d745cd982b7a8b9b596b25/raw/54e6019929822779cf7dceed67efa25c21069a57/levenshtein.ll"

# The GPU race.
download sandsnip3r.cu \
    "$gist/SandSnip3r/e2f3ba0a808623b376e4752d95f570af/raw/948186dbcb12ef287ee56af678b3cc6cd3ad4813/levenshtein_cuda.cu"
checkout seqblaze https://github.com/astding/seqblaze.git 9da79632109bf28d515e9849141d25cbd3516cb6
checkout editdist-bench https://github.com/karims/editdist-bench.git a785d0744539d4f7227a158a2602ae84fdb9b7bd
checkout cuda-edit-distance-wavefront https://github.com/jacobgeisen/cuda-edit-distance-wavefront.git \
    03399dd0c8efac01a8348c159c4136e6aaafbb69

sha256sum --quiet -c "$bench/sources.sha256"
echo "All sources are in $PWD."

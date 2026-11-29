#!/bin/sh
# Builds and runs Tests/PresetCheck.cpp against the plugin code of an existing CMake build (macOS).
# Usage: Tests/run_preset_check.sh [build directory, default build-dev] [parallel jobs, default: CPU count]
# The compile flags are read from the build's own build.ninja, so the check uses the same JUCE settings.
# The presets are split over several copies of the check running side by side; their results are added up.
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/${1:-build-dev}"
JOBS="${2:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}"
LIB="$BUILD/SKIFT_artefacts/Release/libSKIFT_SharedCode.a"
OUT="$BUILD/preset_check"
XCODE=/Applications/Xcode.app/Contents/Developer

[ -f "$LIB" ] || { echo "Build the plugin first: cmake --build \"$BUILD\" --target SKIFT" >&2; exit 2; }

DEFINES="$(grep -m1 'DEFINES = ' "$BUILD/build.ninja" | sed 's/.*DEFINES = //')"

eval DEVELOPER_DIR="$XCODE" /usr/bin/c++ -std=c++17 -O1 -arch arm64 \
    -isysroot "$XCODE/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk" \
    $DEFINES -DNDEBUG \
    '-I"$BUILD/SKIFT_artefacts/JuceLibraryCode"' -I/Applications/JUCE/modules '-I"$ROOT/Source"' \
    '"$ROOT/Tests/PresetCheck.cpp"' '"$LIB"' '"$BUILD/libSkiftAssets.a"' \
    -framework Accelerate -framework AudioToolbox -framework AudioUnit -framework CoreAudio \
    -framework CoreAudioKit -framework CoreMIDI -framework CoreFoundation -framework Cocoa \
    -framework Carbon -framework IOKit -framework QuartzCore -framework WebKit -framework Security \
    -framework Metal -framework MetalKit -framework CoreVideo -framework DiscRecording -framework Foundation \
    -o '"$OUT"'

if [ "$JOBS" -le 1 ]; then
    exec "$OUT"
fi

RESULTS="$(mktemp -d)"
trap 'rm -rf "$RESULTS"' EXIT
i=0
while [ "$i" -lt "$JOBS" ]; do
    "$OUT" "$i" "$JOBS" > "$RESULTS/$i.txt" 2>&1 &
    i=$((i + 1))
done
wait || true

# Problems first, in preset order of the shards, then the summed totals
grep -h -E '^(FAIL|WARN)' "$RESULTS"/*.txt || true
cat "$RESULTS"/*.txt | awk -F'\t' -v jobs="$JOBS" '
    $1 == "SHARD" {
        checked += $2; failed += $3; warned += $4; shards++
        if (quiet == "" || $5 < quiet) { quiet = $5; quietName = $7 }
        if (loud == "" || $6 > loud) { loud = $6; loudName = $8 }
    }
    END {
        printf "%d factory presets checked: %d failed, %d with warnings\n", checked, failed, warned
        if (checked > 0) printf "held RMS from %.4f (%s) to %.4f (%s)\n", quiet, quietName, loud, loudName
        if (shards != jobs) printf "FAIL  %d of %d parallel checks did not finish (crash?)\n", jobs - shards, jobs
        exit (failed > 0 || shards != jobs) ? 1 : 0
    }'

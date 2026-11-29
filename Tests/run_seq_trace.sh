#!/bin/sh
# Builds and runs Tests/SeqTrace.cpp against the plugin code of an existing CMake build (macOS) and writes the
# note log of every SEQ pattern and ARP / SEQ factory preset to one file, in a fixed order.
# Usage: Tests/run_seq_trace.sh <log file> [build directory, default build-dev] [parallel jobs, default: CPU count]
# Compare two logs with diff (or cmp): a sequencer change that plays the same leaves them identical.
set -eu

[ $# -ge 1 ] || { echo "Usage: $0 <log file> [build directory] [jobs]" >&2; exit 2; }
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LOG="$1"
BUILD="$ROOT/${2:-build-dev}"
JOBS="${3:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}"
LIB="$BUILD/SKIFT_artefacts/Release/libSKIFT_SharedCode.a"
OUT="$BUILD/seq_trace"
XCODE=/Applications/Xcode.app/Contents/Developer

[ -f "$LIB" ] || { echo "Build the plugin first: cmake --build \"$BUILD\" --target SKIFT" >&2; exit 2; }

DEFINES="$(grep -m1 'DEFINES = ' "$BUILD/build.ninja" | sed 's/.*DEFINES = //')"

eval DEVELOPER_DIR="$XCODE" /usr/bin/c++ -std=c++17 -O1 -arch arm64 \
    -isysroot "$XCODE/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk" \
    $DEFINES -DNDEBUG \
    '-I"$BUILD/SKIFT_artefacts/JuceLibraryCode"' -I/Applications/JUCE/modules '-I"$ROOT/Source"' \
    '"$ROOT/Tests/SeqTrace.cpp"' '"$LIB"' '"$BUILD/libSkiftAssets.a"' \
    -framework Accelerate -framework AudioToolbox -framework AudioUnit -framework CoreAudio \
    -framework CoreAudioKit -framework CoreMIDI -framework CoreFoundation -framework Cocoa \
    -framework Carbon -framework IOKit -framework QuartzCore -framework WebKit -framework Security \
    -framework Metal -framework MetalKit -framework CoreVideo -framework DiscRecording -framework Foundation \
    -o '"$OUT"'

RESULTS="$(mktemp -d)"
trap 'rm -rf "$RESULTS"' EXIT
i=0
while [ "$i" -lt "$JOBS" ]; do
    "$OUT" "$i" "$JOBS" > "$RESULTS/$i.txt" 2> "$RESULTS/$i.err" &
    i=$((i + 1))
done
FAILED=0
wait || FAILED=1

# Put the cases back in order: each starts with a "#CASE nnnn" line
awk -v dir="$RESULTS" '/^#CASE /{ if (file) close(file); file = dir "/case-" $2 ".txt" } { print > file }' "$RESULTS"/[0-9]*.txt
cat "$RESULTS"/case-*.txt > "$LOG"
echo "$(grep -c '^#CASE ' "$LOG") cases, $(grep -c ' on ' "$LOG") note-ons, written to $LOG"
[ "$FAILED" -eq 0 ] || { echo "FAIL  a trace run did not finish (crash?)" >&2; cat "$RESULTS"/*.err >&2; exit 1; }

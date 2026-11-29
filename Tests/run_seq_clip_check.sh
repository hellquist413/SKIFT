#!/bin/sh
# Builds and runs Tests/SeqClipCheck.cpp (the SEQ clip: text, limits, conversions, sessions, presets) against
# the plugin code of an existing CMake build (macOS).
# Usage: Tests/run_seq_clip_check.sh [build directory, default build-dev]
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/${1:-build-dev}"
LIB="$BUILD/SKIFT_artefacts/Release/libSKIFT_SharedCode.a"
OUT="$BUILD/seq_clip_check"
XCODE=/Applications/Xcode.app/Contents/Developer

[ -f "$LIB" ] || { echo "Build the plugin first: cmake --build \"$BUILD\" --target SKIFT" >&2; exit 2; }

DEFINES="$(grep -m1 'DEFINES = ' "$BUILD/build.ninja" | sed 's/.*DEFINES = //')"

eval DEVELOPER_DIR="$XCODE" /usr/bin/c++ -std=c++17 -O1 -arch arm64 \
    -isysroot "$XCODE/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk" \
    $DEFINES -DNDEBUG \
    '-I"$BUILD/SKIFT_artefacts/JuceLibraryCode"' -I/Applications/JUCE/modules '-I"$ROOT/Source"' \
    '"$ROOT/Tests/SeqClipCheck.cpp"' '"$LIB"' '"$BUILD/libSkiftAssets.a"' \
    -framework Accelerate -framework AudioToolbox -framework AudioUnit -framework CoreAudio \
    -framework CoreAudioKit -framework CoreMIDI -framework CoreFoundation -framework Cocoa \
    -framework Carbon -framework IOKit -framework QuartzCore -framework WebKit -framework Security \
    -framework Metal -framework MetalKit -framework CoreVideo -framework DiscRecording -framework Foundation \
    -o '"$OUT"'

exec "$OUT"

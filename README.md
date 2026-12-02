# SKIFT

![SKIFT's synth page: a sample, an FM and a wavetable oscillator, with FX-SEQ playing the effects](docs/images/skift.png)

<img src="docs/images/vst-compatible.png" alt="VST Compatible" width="110" align="right">

SKIFT is a polyphonic software synthesizer by Hellquist Music, built with JUCE. It runs as a VST®3, an
Audio Unit and a standalone app on macOS, and as a VST3 and a standalone app on Windows; a CLAP
plugin can be built as an option. Windows builds link the C++ runtime statically, so they need no
Visual C++ Redistributable.

- **Three sequencers that play together**: FX-SEQ plays the effects step by step (gate, chop,
  filter, reverb, echo, ratchets, pitch and any effect of the rack), SEQ plays a clip of notes from a
  piano roll, and the ARP arpeggiates on top of it. Run one, two or all three at once.
- **Three oscillators**, each switchable between analog shapes, wavetables, FM, noise, a sub
  oscillator and samples.
- **Two filters** with a wide range of models, run in series or in parallel.
- **Six envelopes**, two LFOs and a step modulator, routed through a 16-slot modulation matrix or by
  mapping a source straight onto any knob.
- **An eight-slot effects rack**, macros, chord mode, microtuning and 185 factory presets.

The user manual is in [docs/MANUAL.md](docs/MANUAL.md). The release page is
[skift.hellquist.org](https://skift.hellquist.org).

<a href="https://www.paypal.com/donate/?hosted_button_id=LLUK5MD27Y7VG"><img src="docs/images/donate.svg" width="300" height="64" alt="Donate to SKIFT via PayPal"></a>

## Download and install

Download the newest version from the [releases page](https://github.com/hellquist413/SKIFT/releases/latest):

| File | Contains | Install to |
|---|---|---|
| `SKIFT-macOS-VST3.zip` | `SKIFT.vst3` (Apple silicon and Intel, macOS 11 or newer) | `~/Library/Audio/Plug-Ins/VST3/` |
| `SKIFT-macOS-AU.zip` | `SKIFT.component` | `~/Library/Audio/Plug-Ins/Components/` |
| `SKIFT-macOS-Standalone.zip` | `SKIFT.app` | `/Applications/` |
| `SKIFT-Windows-VST3.zip` | `SKIFT.vst3` (64-bit) | `C:\Program Files\Common Files\VST3\` |
| `SKIFT-Windows-Standalone.zip` | `SKIFT.exe` (64-bit) | anywhere |

Unzip, move the file to the folder in the table and rescan plugins in your host.

**macOS:** the builds are not notarized by Apple, so macOS blocks them the first time. For the app,
try to open it once, then choose **Open Anyway** in System Settings → Privacy & Security. For the
plugins (which the host opens, not you), remove the download flag in Terminal instead:

```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/SKIFT.vst3 ~/Library/Audio/Plug-Ins/Components/SKIFT.component
```

**Windows:** SmartScreen may warn about an unknown publisher; choose **More info → Run anyway**.

## Support SKIFT

SKIFT is free. If you use it and want to support its development, you can
[donate via PayPal](https://www.paypal.com/donate/?hosted_button_id=LLUK5MD27Y7VG). The **DONATE** key in SKIFT's header opens the same page.

## Building

Requirements: CMake 3.22 or newer, a C++20 compiler (Xcode on macOS, Visual Studio with MSVC on
Windows) and the JUCE framework (the releases use JUCE 9.0.6). By default CMake looks for JUCE in `/Applications/JUCE` on macOS and
in `../JUCE` next to this folder on Windows; pass `-DJUCE_ROOT=<path>` to use another copy. When there is
no JUCE at that path, CMake downloads JUCE 9.0.6 the first time you configure, so a fresh clone builds
with only CMake and a compiler installed.

```bash
cmake -S . -B build-dev -G Ninja -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build-dev --target SKIFT_All
```

The plugins land in `build-dev/SKIFT_artefacts/Release/` (`VST3/`, `AU/`, `Standalone/`).

**CLAP (optional).** Configure with `-DSKIFT_BUILD_CLAP=ON` and build the `SKIFT_CLAP` target; the
plugin lands in `CLAP/`. CMake then fetches the CLAP wrapper, pinned to an exact version, so that
configure needs a network connection.

```bash
cmake -S . -B build-clap -G Ninja -DCMAKE_BUILD_TYPE=Release -DSKIFT_BUILD_CLAP=ON
```

```bash
cmake --build build-clap --target SKIFT_CLAP
```
They are not copied into the system's plugin folders; copy them yourself to try them in a host.

On Linux (there is no release for it yet, but it builds and CI checks it), install the libraries JUCE
needs first; on Debian and Ubuntu:

```bash
sudo apt-get install ninja-build pkg-config libasound2-dev libjack-jackd2-dev ladspa-sdk libcurl4-openssl-dev libfreetype-dev libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev libxrandr-dev libxrender-dev libwebkit2gtk-4.1-dev libglu1-mesa-dev mesa-common-dev
```

On macOS, if configuring fails with a `tapi` or "unknown architecture" error, point CMake at Xcode
instead of the Command Line Tools, and set its SDK too (JUCE's helper tool `juceaide` is configured
on its own and does not see `CMAKE_OSX_SYSROOT`). Then configure in an empty build folder:

```bash
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
export SDKROOT=$DEVELOPER_DIR/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
```

## Checking the presets

Configure with `-DSKIFT_BUILD_TESTS=ON` to build the checks in `Tests/` and run them with `ctest`.
`PresetCheck` plays a note through every factory preset and fails on silence, non-finite output,
clipping or a tail that never ends; `SeqClipCheck` covers the SEQ clip; `SessionCheck` feeds SKIFT
damaged sessions and preset files and fails if one crashes it or makes its output non-finite;
`MultiCoreCheck` fails if the MULTI-CORE setting changes a single sample of any preset. Every
pull request runs them on macOS, Windows and Linux (`.github/workflows/ci.yml`).

```bash
cmake -S . -B build-dev -G Ninja -DCMAKE_BUILD_TYPE=Release -DSKIFT_BUILD_TESTS=ON
cmake --build build-dev --target PresetCheck SeqClipCheck SessionCheck MultiCoreCheck SeqTrace
ctest --test-dir build-dev --output-on-failure --parallel 4
```

`SeqTrace` is not run by ctest: it writes a log of every note the sequencers play, to compare before
and after a change to the sequencer (`Tests/run_seq_trace.sh`).

`Tests/run_preset_check.sh` builds a small program against an existing build and plays a note through
every factory preset. It fails on silence or on non-finite output. The presets are split over one
process per CPU core; a second argument sets the number of processes.

```bash
Tests/run_preset_check.sh build-dev
```

## Contributing

Bug reports, presets, testing in your host, manual fixes and code are all welcome. Start with
[CONTRIBUTING.md](CONTRIBUTING.md).

## Releases and updates

SKIFT looks for a newer release of this repository once a day and offers a link to it in its header.
How to publish a release that the check picks up is described in
[docs/RELEASING.md](docs/RELEASING.md).

## Layout

| Path | Contents |
|---|---|
| `Source/PluginProcessor*`, `SynthVoice.*` | Presets and the audio engine; the parameters (`PluginProcessorParameters.cpp`), the chord generator, ARP and SEQ (`PluginProcessorSequencers.cpp`); the voices |
| `Source/Data/` | Oscillators, filters, envelopes, LFOs, modulation matrix, FX chain, FX-SEQ engine |
| `Source/UI/` | The editor's panels, the Studio Hardware look, settings, donate and update check |
| `Source/Presets/` | The preset manager |
| `Tests/` | The preset check, the SEQ clip check, the session check, the multi-core check, the SEQ trace and the whitespace check |
| `docs/` | The manual, the release procedure, each version's release notes and the [design decisions](docs/DECISIONS.md) |
| `site/` | The release page at skift.hellquist.org |

## Licence

SKIFT is free software: you can redistribute it and/or modify it under the terms of the
[GNU Affero General Public License version 3](LICENSE), as published by the Free Software
Foundation. It is distributed without any warranty. SKIFT is built with
[JUCE](https://juce.com), used under its AGPLv3 licence.

## Third-party material

The Christmas theme's moss texture is ambientCG's Moss002 ([ambientcg.com](https://ambientcg.com),
CC0).


The SEQ score "Ballade No. 1 (Chopin)" uses the notes of the Mutopia Project edition of Chopin's
Première Ballade, Op. 23 (Klindworth; Bote & Bock, n.d. [1880]), typeset by Javier Ruiz-Alma
([mutopiaproject.org](https://www.mutopiaproject.org/cgibin/piece-info.cgi?id=1959)), licensed under
[CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). The adapted note data in
`Source/Data/SeqScoresBallade.h` is shared under the same licence; the file lists what was changed.

## Trademarks

VST is a registered trademark of Steinberg Media Technologies GmbH. Audio Units is a trademark of
Apple Inc. CLAP support comes from
[clap-juce-extensions](https://github.com/free-audio/clap-juce-extensions) (MIT licence).

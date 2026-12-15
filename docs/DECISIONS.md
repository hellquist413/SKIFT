# Design decisions

Why SKIFT is built the way it is. Each entry is a rule that still holds, with the reason behind it, so
a change that breaks one is made on purpose and not by accident. The code comments say how; this page
says why.

## How changes land

- **Every change goes through a pull request against `main` in this repository**, the maintainer's
  own included, so all changes are reviewed and checked the same way.
- **Contributions come in under AGPL-3.0, the licence SKIFT goes out under.** There is no separate
  contributor agreement, so contributing needs nothing more than a pull request.
- **`main` is the development branch, and a release is tested before it is tagged.** A pull request
  is merged once CI is green. Nothing on `main` reaches users until a version tag is pushed (only
  `site/` is published straight from `main`), so the build is played in a host before tagging, not
  before each merge. A separate development branch would only mean merging each change twice for
  the same check.
- **Every pull request that changes code or the build is built and checked by CI**
  (`.github/workflows/ci.yml`). macOS builds VST3, AU and the standalone app, Windows and Linux build
  VST3 and the standalone app, and all three run the checks with `ctest`: `PresetCheck` plays every factory preset,
  split in four parts, `SeqClipCheck` covers the SEQ clip, `SessionCheck` feeds damaged sessions
  and preset files, and `MultiCoreCheck` checks that MULTI-CORE sounds the same. Before this, only one Mac could run the checks, so a pull request could not show
  that it broke nothing. Linux has no release yet; building it on every pull request keeps the code
  portable, so a Linux release stays a packaging step rather than a port.
- **Whitespace is checked, the layout of the code is not.** CI fails a change with tabs, trailing
  spaces, CRLF line endings or a file without a final newline (`Tests/check_whitespace.sh`, with the
  rules in `.editorconfig`), text included. A code formatter (clang-format) was tried and not chosen: set
  as close to SKIFT's style as it goes, it still rewrote about 11,000 of 61,000 lines, most of them hand
  layout worth keeping, such as preset tables, aligned columns and short related calls on one line.
- **Changes that only touch text are not built**: docs, the site, Markdown files, the licence and the
  issue forms cannot change the plugin, so CI skips the builds instead of making them wait about 15
  minutes. The `CI result` job reports on every pull request either way, so it is the one check `main`
  can require.
- **Workflows stay on current major versions of their actions**, so a release or a site update never
  fails because GitHub retired the runtime an old version needs.

## Saved sessions and presets

A host stores a session as SKIFT's state plus the plugin's identity. Anything that changes either can
silently change or break a user's old projects.

- **The plugin codes never change.** `PLUGIN_CODE "SYNF"` and `PLUGIN_MANUFACTURER_CODE "Hell"` in
  `CMakeLists.txt` predate the name SKIFT and stayed through the rename. Hosts find the plugin in a
  saved project by these codes, not by its name.
- **Parameter IDs are never renamed or removed, and new parameters are appended.** `createParams` adds
  them in versioned blocks (`V3.0 Append-Only Extensions` and onwards). A parameter that is no longer
  used stays in the list.
- **A stored value keeps its meaning.** Choices such as a distortion type or a pitch mode are stored as
  numbers, so a choice can be renamed freely but never reordered or removed.
- **New behaviour is opt-in for old states.** When a feature changes what an existing control does,
  states saved before it load with the old behaviour, and only new patches get the new one. Examples:
  SEQ got its own gate, swing, multiply, sync, rate, retrigger and meter, and states saved before
  that take the values they shared with the ARP. ARP + SEQ got Follow SEQ, and older sessions load in
  Layer, the mode that existed then.
- **Data that is not a parameter travels as a property older builds skip.** The SEQ clip is stored as
  `SEQ_CLIP` beside the parameters. A state without one rebuilds the clip from its step pattern
  (`PluginProcessor.cpp`, where the clip is read from a state).
- **Factory presets keep their ids** when they are renamed or moved to another group, so favourites
  and sessions still find them.
- **Every new factory preset sets each mode switch (CHORD, SEQ, ARP) explicitly**, so it never
  inherits a mode from the preset played before it.
- **User files live in a plain `SKIFT` folder** (`~/Library/Application Support/SKIFT`,
  `%APPDATA%\SKIFT`). Older folders are moved there on first use. Earlier folder names appear only
  in `Source/Data/AppPaths.h`, which exists to read them.
- **pluginval's "Plugin state restoration" failures on boolean parameters are left as they are.** At
  strictness 10, pluginval sets a random raw value on every parameter, saves the state, sets new
  random values, restores the state and compares the raw values. `juce::AudioParameterBool` keeps the
  raw float it is given (0.538 stays 0.538), while Choice and Int parameters snap theirs. On restore,
  JUCE skips a parameter whose snapped value already matches the saved one, so a boolean left at 0.538
  keeps 0.538 when the saved value is 1. The on/off state is always restored, so nothing changes in
  what SKIFT plays or saves. Snapping would mean replacing `juce::AudioParameterBool` at all 68 places
  a boolean parameter is created, for a difference no one can hear. If that is ever done, the new
  class must keep `isBoolean()`, `isDiscrete()` and `getNumSteps()`, since the AU and LV2 wrappers use
  `isBoolean()` to show the parameter as a toggle. pluginval is not run in CI (issue #21).

## The audio thread

Nothing called from `processBlock` may allocate memory, take a lock, touch files or the network, or
call into the UI. A missed audio deadline is a click in the user's recording, and hosts differ in how
much slack they give.

- **Parameters are read through cached pointers**, not looked up by string on each block.
- **Data the UI replaces is handed over, never shared.** A new SEQ clip is published atomically, and
  the audio thread marks the clip it plays with a hazard pointer (`seqClipInUse`). The old clip is
  freed on the message thread once the audio thread has let go. Custom sample buffers are swapped the
  same way: the oscillator takes the sample once per block, and replaced buffers are freed on the
  message thread.
- **Several cores render the voices only when the user asks, and never change the sound.** With
  MULTI-CORE on, the sounding voices are computed side by side on a few worker threads and the audio
  thread, then added to the output one by one in the usual order, so the result is the same, bit for
  bit, as rendering them in turn (`MultiCoreCheck`). The audio thread never sleeps or locks for it:
  it hands the voices over through atomics, wakes the workers with a semaphore, takes voices itself
  and waits only for those a worker is already rendering. That wait lasts as long as the system lets
  the worker run: the workers are real-time threads and join the host's audio workgroup on macOS, but
  where a system will not give them real-time priority they run at the highest normal one. Each SKIFT
  starts its own workers, one fewer than the physical cores. So it is off by default, for the user to
  try when one heavy SKIFT runs out of time, since hosts that spread plugins over the cores, or many
  SKIFTs at once, can do better without the extra threads (issue #6).
- **Effects accept any block size.** Chorus, phaser and flanger split a host block that is longer than
  the size they were prepared for, instead of trusting the host's announced maximum.
- **Each plugin instance owns its own sample files**, so two instances in one project never swap
  sounds. A session without a file clears the slot. A missing file keeps its path in the session, so
  the sound comes back when the file does.

## Sound and levels

- **Each distortion type has its own gain range, pre- and post-EQ and level trim.** With one shared
  pre-gain they all clipped to the same square wave from DRIVE 0.5 and sat 7–11 dB apart. Parameter
  IDs, type order and names stayed the same.
- **A change to a sound's level is followed by re-levelling the factory presets.** After the
  distortion change, the affected presets were measured old against new and brought back to within
  0.35 dB of their old level. `PresetCheck` catches silence, non-finite output, clipping and
  endless tails, but not a level shift, so that comparison is done by hand.
- **Glide in the mono and unison modes starts from the pitch the voice is at**, even when the
  previous key is already released. The ARP and SEQ release each note before the next, so glide
  depending on a held key did nothing for them. Poly already worked this way.
- **ARP auto-play notes use velocity 110/127**, not full velocity, so they sit at the level of
  played notes rather than above them.
- **Shared modulation targets follow the strongest voice, not the average.** Averaging thins the
  effect as more voices play. The master output has a DC blocker.
- **Written-out pieces must fit the voice count.** A piece that lets more notes ring than the voices
  can hold steals voices from notes still meant to sound. The Ballade data therefore lets at most 14
  notes ring on a 16-voice patch (`Source/Data/SeqScoresBallade.h`).

## The sequencers

- **SEQ and the ARP have their own clocks and controls.** When they shared gate, multiply, sync, rate,
  retrigger, meter and swing, turning a knob on one page changed the other.
- **An ARP started while SEQ runs joins SEQ's grid** instead of starting its own clock at the moment
  it is switched on, which put its notes up to half a step off.
- **A new division, MULTIPLY or RATE takes over at the next step of the new grid**, instead of
  waiting for a slow step to run out. PLAY always starts the pattern on its first step.
- **Sequencer timing changes are proven with a trace.** `SeqTrace` (built with
  `-DSKIFT_BUILD_TESTS=ON`, or by `Tests/run_seq_trace.sh`) logs every note of all patterns and SEQ
  presets. The log before and after a change must be identical, or the difference explained. It is
  not run in CI, because only a comparison of two logs says anything.

## Build and distribution

- **CMake only.** The Projucer project was removed: CMake generates JUCE's glue code itself, and two
  build systems drift apart.
- **One JUCE version everywhere.** Releases, CI and a fresh clone all build with the same JUCE tag, so
  what CI checks is what users get. It is set in three places that change together:
  `SKIFT_JUCE_TAG` in `CMakeLists.txt`, and `JUCE_TAG` in `release.yml` and `ci.yml`.
- **A fresh clone builds with only CMake and a compiler.** When `JUCE_ROOT` holds no JUCE, CMake
  fetches that tag. With JUCE installed, configuring needs no network.
- **CLAP is opt-in** (`-DSKIFT_BUILD_CLAP=ON`), since JUCE has no CLAP format of its own and the
  wrapper is fetched at configure time.
- **Windows links the MSVC runtime statically**, so the `.exe` and `.vst3` run without the Visual C++
  Redistributable installed.
- **macOS draws through JUCE's Metal layer.** It keeps scattered repaint areas apart instead of
  merging them into one large area to redraw.
- **Releases are built only from version tags, by GitHub Actions.** A release stays a draft until every
  file is attached, and the files have fixed names. The download links on the site always point at
  the newest release, and the update check never offers a release without downloads. See
  [RELEASING.md](RELEASING.md).
- **The update check reads as little as it can.** From GitHub's answer it uses only the tag and the
  branch it was made from. The page it opens is fixed in the code, the answer is cached for a day,
  failures are silent, and Settings turns it off.

## The interface

- **Nothing decorative covers a control.** Themes and light effects sit in gaps and on edges, and stay
  out of open overlays.
- **A module that is switched off is greyed but stays usable**, so a sound can be set up before the
  module is switched on.
- **Drawing costs are paid once.** Decorative layers are rendered once per layout and scale and then
  copied, as native images the platform caches. Long, high-frequency lines in the scopes are drawn in
  chunks, because stroking one long path in CoreGraphics slows down far more than in proportion to
  its length.
- **ECO mode is a real saving:** 20 frames per second, scopes paused, themes and light effects off,
  and the piano roll and macro display follow the lower rate.
- **The scopes stop reading and drawing under overlays** such as settings and donate.

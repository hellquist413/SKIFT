# Contributing to SKIFT

Thanks for wanting to help. SKIFT is free and open source (AGPL-3.0), and there are several ways in
that need no C++ at all.

| You want to | Start here |
|---|---|
| Report a bug or a crash | [Open a bug report](https://github.com/hellquist413/SKIFT/issues/new?template=bug_report.yml) |
| Suggest a feature | [Open a feature request](https://github.com/hellquist413/SKIFT/issues/new?template=feature_request.yml) |
| Share a preset | [Submit a preset](https://github.com/hellquist413/SKIFT/issues/new?template=preset_submission.yml) |
| Test SKIFT in your host | Report what works and what does not, with your host, its version and your OS ([`host-compat`](https://github.com/hellquist413/SKIFT/labels/host-compat)) |
| Improve the manual | Edit [docs/MANUAL.md](docs/MANUAL.md) and open a pull request |
| Change the code | Read on |

Issues and pull requests are in English, so everyone can follow them. Everyone taking part follows
the [code of conduct](CODE_OF_CONDUCT.md). A security problem goes to a private report, not to an
issue: [SECURITY.md](SECURITY.md) says how.

## Before you change code

Read [docs/DECISIONS.md](docs/DECISIONS.md). It lists the rules SKIFT is built on and why: what keeps
users' saved sessions loading, what the audio thread may never do, how a change to a sound's level or
to the sequencers' timing is proven. A pull request that breaks one of them needs to say so and why.

Good first issues are labelled
[`good first issue`](https://github.com/hellquist413/SKIFT/labels/good%20first%20issue). The
[Layout](README.md#layout) table in the README says where each part of the code lives.

## Build and check

[Building](README.md#building) in the README has the requirements and the macOS setup notes. With
the checks, on macOS (the commands use [Ninja](https://ninja-build.org), `brew install ninja`):

```bash
cmake -S . -B build-dev -G Ninja -DCMAKE_BUILD_TYPE=Release -DSKIFT_BUILD_TESTS=ON
cmake --build build-dev --target SKIFT_Standalone PresetCheck SeqClipCheck SessionCheck MultiCoreCheck SeqTrace
ctest --test-dir build-dev --output-on-failure --parallel 4
```

The standalone app is the quickest way to try a change: `build-dev/SKIFT_artefacts/Release/Standalone/`.

On Windows, with Visual Studio's generator as CI uses it:

```bash
cmake -S . -B build-dev -A x64 -DSKIFT_BUILD_TESTS=ON
cmake --build build-dev --config Release --target SKIFT_Standalone PresetCheck SeqClipCheck SessionCheck MultiCoreCheck SeqTrace --parallel
ctest --test-dir build-dev -C Release --output-on-failure --parallel 4
```

The app then lands in `build-dev/SKIFT_artefacts/Release/Standalone/` too, or in `Debug/` with
`--config Debug`.

## Pull requests

1. Fork the repository and branch from `main`.
2. Keep one change per pull request; small ones get reviewed sooner.
3. Follow the style around you: four spaces, braces on their own line, and comments that say why,
   not what. [.editorconfig](.editorconfig) sets the whitespace for most editors; no tabs, trailing
   spaces or CRLF line endings, and a newline at the end of each file. `Tests/check_whitespace.sh`
   checks the files you have staged, as CI does.
4. Make sure the CI checks pass: macOS, Windows and Linux all build SKIFT and run the checks, and `CI result`
   must pass before a pull request can be merged.
5. Fill in the pull request template: what changed, why, and how you tested it in a host.

By opening a pull request you agree that your contribution is licensed under the
[GNU AGPL-3.0](LICENSE), like the rest of SKIFT.

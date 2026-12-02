# Releasing SKIFT

SKIFT looks for updates on its own: once a day it asks GitHub for the newest release of this
repository and, when that release is newer than the running version, shows an **UPDATE** key in the
header that opens the release's download page. This page describes how to publish a release so that
check finds it.

## How the check decides

- It reads `https://api.github.com/repos/hellquist413/SKIFT/releases/latest`.
- Drafts and pre-releases are ignored.
- The release must be made from `main` (or from a tag on a commit, which is how a tag pushed from
  `main` shows up).
- The tag is the version: `v1.0.1` or `1.0.1`. Two to four numbers separated by dots; anything else,
  such as `v1.1.0-beta`, is ignored.
- It is compared number by number with the version the plugin was built with, which comes from
  `project(SKIFT VERSION x.y.z)` in `CMakeLists.txt`. `1.10.0` is newer than `1.9.9`.
- The **UPDATE** key always opens `https://github.com/hellquist413/SKIFT/releases/latest`; no address
  is ever taken from GitHub's answer.

**While the repository is private, GitHub answers "not found" to everyone who is not signed in, so no
user will ever see the UPDATE key.** The check starts working the moment the repository (or its
releases) is public.

## Steps

Releases are built by GitHub Actions (`.github/workflows/release.yml`) when a version tag is pushed:
macOS universal (Apple silicon and Intel, macOS 11 or newer) and Windows x64. The workflow attaches
the files under fixed names, so the download buttons on [skift.hellquist.org](https://skift.hellquist.org)
always point at the newest release:

`SKIFT-macOS-VST3.zip`, `SKIFT-macOS-AU.zip`, `SKIFT-macOS-Standalone.zip`,
`SKIFT-Windows-VST3.zip`, `SKIFT-Windows-Standalone.zip` and `SHA256SUMS.txt`.

1. On `main`, raise the version in `CMakeLists.txt`:

   ```cmake
   project(SKIFT VERSION 1.0.1)
   ```

2. Write the release notes in `docs/releases/v1.0.1.md` (the workflow refuses a tag without them).

3. Build and check locally:

   ```bash
   cmake --build build-dev --target SKIFT_All
   ```

   ```bash
   Tests/run_preset_check.sh build-dev
   ```

   Then play the build in a host. Everything merged since the last tag has only been through CI,
   which checks that the presets sound but not how they sound, so listen to the presets and
   features those changes touched.

4. Commit both on `main`, push, then tag that commit and push the tag:

   ```bash
   git tag v1.0.1
   ```

   ```bash
   git push origin v1.0.1
   ```

5. The workflow checks that the tag matches the version in `CMakeLists.txt`, builds both platforms,
   creates the release as a draft, attaches the files and then publishes it. Only then does the
   update check see it.

The builds are not signed with an Apple Developer ID or a Windows certificate; the README tells
users how to open them.

## Testing the check without publishing

The check keeps its last answer for a day in `update_check.xml` next to SKIFT's `ui_settings.xml`
(see the manual for where that is). Delete that file to make SKIFT ask again on its next start.
Turning **UPDATE CHECK** off in the settings stops the check entirely.

## Trademarks

VST is a registered trademark of Steinberg Media Technologies GmbH. Audio Units is a trademark of
Apple Inc.

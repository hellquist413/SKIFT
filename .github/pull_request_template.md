## What changes

<!-- One or two sentences. Link the issue it fixes, if any: "Fixes #12". -->

## Why

## How it was tested

- [ ] The CI checks pass
- [ ] Tried in a host (which one, which format, which OS):
- [ ] If it touches ARP, SEQ or FX-SEQ timing: the `SeqTrace` logs before and after are identical, or the difference is explained below
- [ ] If it changes a sound's level: the affected factory presets were compared old against new and re-levelled (`PresetCheck` does not catch a level shift)
- [ ] If it adds a factory preset: it sets CHORD, SEQ and ARP explicitly
- [ ] No rule in [docs/DECISIONS.md](https://github.com/hellquist413/SKIFT/blob/main/docs/DECISIONS.md) is broken, or the reason is given below

## Notes for the reviewer

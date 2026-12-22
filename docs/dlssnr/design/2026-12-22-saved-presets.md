# Saved NR presets (2026-12-22)

Status: implemented, host-tested in [`nr-saved-presets`](../../../tests/nr-saved-presets/README.md). Not opened in a game.

The full NR panel has a "Saved presets" section: load, overwrite, delete (asks first), save as new, rename. Nothing
changes until one is used. A preset is one file, `nr-presets/<name>.ini` beside OptiScaler, with `OptiScaler.ini`'s own
sections and keys, so it can be copied to another game's folder.

The feature is **wilsjo2's** (`e468b65d`), read through **ShyVortex's** port (`a20d827a`, `ef6afa9c`); GPL-3.0. Their
calibrator, which tunes the sliders toward a preset, is left out.

## What a preset holds

What decides NR's picture and cost: the model settings, the passes and their overrides, resolution and periphery,
cadence, strengths and limits, stability, picture adjustments, and white point with its trims.

It leaves alone where and when NR runs, facts about the game's buffers (guides, motion, exposure anchors), and the
menu, comparison and diagnostics. The suite lists every key with its group, and a new `[DlssNr]` key fails there until
it is put on one side.

## Rules

- **Explicit values.** Every key is written, defaults too, so a preset does not change if a default does. Theirs leaves
  unset keys out.
- **A missing or unreadable key becomes its default,** not whatever was set before. The model keys keep their ranges.
- **An equal value is not written.** A value that a game profile set for one run then stays one instead of being saved.
- **Loading changes the running settings only.** Save Settings keeps them, as with any other control. Changing the model
  preset, resolution or pass count rebuilds what it always rebuilt.
- **A file is a preset only with `PresetVersion`,** so another `.ini` dropped in the folder cannot reset everything.
- **Writes go to a temporary file first,** then replace the old one.
- Names: 64 bytes, no path characters, no Windows device names. A free name is suggested for playing without a keyboard.

## Validation

- MSVC Release build: success. Local `OptiScaler.dll` SHA-256
  `3c3bfc1fa408bac0fd550e2b7afd43fcfbb8753a86b7b9137a66c679cdffc0c0`; not a CI artifact.
- Host tier, strict, in two shards: every suite but `lsfg-shader-library`, which fails on this machine because it reads
  the installed Lossless Scaling 3.3 DLL. The menu preview draws the section in English and Portuguese.
- Wine tier: `dlssnr-loopback`, `fg-provider-d3d12`, `fg-inputs-d3d12` and `dx11-scene-transport`. None of them opens
  the menu or loads a preset.

## Still to do

Use it in a game: typing a name in the overlay, loading a preset that changes model, resolution and passes at once.

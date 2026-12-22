# Sleep before the input sample (2026-12-22)

`[fakenvapi] SleepBeforeInput=true`, off by default. Menu: Low Latency, "Sleep before the input sample", shown with the
XeLL and LatencyFleX 2 outputs.

Some games send Reflex markers but never call sleep, usually with Reflex off in the game and `ForceReflex=2`. Both
outputs then sleep at `SIMULATION_START`. If the game samples its input before that marker, the wait comes after the
sample and the input gets older. With the option on, the sleep runs in the `INPUT_SAMPLE` marker instead.

## Source

The rule is **janblade's**, from OptiScaler-F5-DLSSNR-Multipass (`4f53cd2d`, `fad4b071`; GPL-3.0), written for XeLL. In
Red Dead Redemption 2 they measured 44 to 46 ms to Present before and 29 ms with the game's own sleep, same cap.
**Those are their numbers. Nothing here was measured in a game yet.**

## When it moves

The input sample sleeps only when all of these hold; otherwise the simulation start sleeps as before:

- the output already decided that the game never sleeps (10 frames for XeLL, 20 for LatencyFleX 2);
- three frames in a row marked their input before their simulation start, on its thread;
- the frame before has ended its simulation, if the game sends that marker;
- that thread does not still have the frame before to present, which the wait would delay.

A frame never sleeps twice. If the game starts to sleep in the middle of a frame, that one call is skipped.

## Differences

- Opt-in here, always on there.
- Also for LatencyFleX 2, whose fallback sleep came from upstream `fb504267`.
- The input marker is still not forwarded to XeLL, as upstream leaves it.
- Their later recovery for frame ids that start over (`e0d92db6`) is not taken. It changes the existing fallback too, for
  every game, and belongs in a change of its own.

## Still to do

Measure in a game that meets the conditions, with and without a frame cap, on both outputs. Tested so far:
[`latency-input-sleep`](../../tests/latency-input-sleep/README.md).

## Validation

- MSVC Release build: success. Local `OptiScaler.dll` SHA-256
  `0e094c8c6ebef702c8f23bc6b4dba253fec9d511e46ef2cd06dab9a364aca1db`; not a CI artifact.
- Host tier, strict, in two shards: every suite but `lsfg-shader-library`, which fails on this machine because it reads
  the installed Lossless Scaling 3.3 DLL.
- Wine tier: `dlssnr-loopback`, `fg-provider-d3d12`, `fg-inputs-d3d12` and `dx11-scene-transport`. None of them runs
  XeLL or LatencyFleX 2; they show that the DLL still works.

# Passes that re-apply the previous change (2026-12-22)

Status: implemented on D3D12 and, for the passes right after the first, on native Vulkan; off by default. Host-tested in
`tests/nr-reapply`; D3D12 also ran through the offline replay (below), Vulkan only as its shader pass on a GPU. **Not run
in a game or on native Windows.**

## What it does

`Reapply=true` in `[DlssNr.PassN]` (second pass on, with `IndividualPassSettings=true`) makes that pass skip the model
and repeat the change of the last pass that ran it. A run of `r` such passes is one small dispatch:

    out = clamp(answer + r * ReapplyGain * (answer - shown))

`shown` and `answer` are what the last model pass read and returned. A later model pass reads the result. The pass has
no NGX instance, so it costs no model time and no model memory, and its other per-pass keys are ignored.
`ReapplyGain` is shared by every such pass, 0 to 2, default 0.81.

## Source

The idea and the gain are **wilsjo2's** (OptiScaler-DLSSNR `4016cd4b`), read through **ShyVortex's** port (`eda033bf`
configuration, `73ccb0bf` shader, `ad5407b3` D3D12 chain, `6d3c1f6b` menu). Both GPL-3.0. wilsjo2 measured Model A at 4K
against two real passes, median PSNR: one pass 32.1 dB, re-applied 39.2 dB at gain 1 and 41.5 dB at 0.81. ShyVortex ran
it in The Last of Us Part II on Windows.

Left out: pass borrowing, NVFP4 and the independent per-pass chain of the same commit. Their Vulkan half (`fec34b40`) sits
in a multi-pass Vulkan chain Retoque does not have; ours does without it (below).

## What differs here, and why

- **Which texture is written.** Their clamp always runs between passes, so a pass is never shown one of the two chain
  textures. Ours is optional. Without it, an extra model pass reads one chain texture and answers in the other, and
  both are inputs of the re-apply. `Reapply::Target` picks a texture that is neither input, and a third one,
  `passReapplySpare`, exists only for shapes that need it (`Reapply::NeedsSpare`).
- **Range.** Their shader saturates. A passthrough float frame can hold values above 1 (`DEVELOPMENT.md` rule 7), so the
  range here is `[0, 1]` widened to hold both inputs. For an encoded picture the two are the same.
- **Non-finite pixels** become what the model was shown, as in the interpass clamp, not mid-grey.
- **The interpass clamp counts model passes.** Its two scratch textures alternate by model pass, so a re-applied pass in
  between cannot make it write the texture it clamps against. `PassFeedback` blends the whole accumulated change.
- **Ignored settings are not settings.** A re-applying pass resolves to one fixed value, so editing its hidden model
  controls neither settles the chain nor resets a history.

## Around it

- Ticking a pass parks its instance through the tracked retirement; unticking builds it again under the usual spacing
  and memory admission. Both reset the passes after it, as does a gain change.
- `completed` still counts passes; `Chain::Routing::Models()` counts model calls, which is what GPU timing brackets and
  what the menu states as cost. The timing contract names the re-applied passes and the gain.
- The gain and the switch are part of the cadence signature, so a stored edit is never carried across a change.
- A reset left pending on a pass without a model would force a model frame forever; the run clears it.

## Native Vulkan

Native Vulkan runs one model ([nr-vk-passes.md](nr-vk-passes.md)). Repeating its change needs no second one, so the
passes from the second on that re-apply, up to the first that does not, run as the same single dispatch between the
model and the resolve, both after and before the upscaler. A later pass that wants the model is ignored, as it was. NR
at present (the Vulkan present host) does not do it.

- The shader is `dlssnr_reapply.hlsl` built as SPIR-V; its D3D12 bytecode does not change. Descriptors are pushed and
  the constants are push constants, as in the guide resample, so nothing is shared between recordings.
- It costs one texture at the working size, made the first time it is needed. If that or the pass cannot be made, the
  plain answer is composed and the log says why; an allocation is tried again after a minute.
- With supersampling, the repeated answer is what gets averaged down.
- `Passes` above 1 used to arm the unfinished chain's device hooks at start. Now only a second *model* pass does.
- The menu has one checkbox and the gain. The checkbox writes `Passes=2`, `IndividualPassSettings=true` and
  `Reapply=true` in `[DlssNr.Pass2]`.

`tests/nr-reapply/vulkan.py` runs the production pass natively on Linux with synchronization validation: three sizes,
gains 0, 0.81, 1.62 and 18, including non-finite and out-of-range pixels. On an RTX 4090 and on llvmpipe the largest
difference from the rule's C++ is one step of the 16-bit float, zero at gain 0, with no validation message.

## Offline replay, 2026-12-22

Moving scene, 640x360, 256 frames, RTX 4090, driver 620.85.02, Proton - Experimental, synchronous mode.

**Existing behaviour.** NR off, one pass, `Passes` 2 and 3, and 3 with `PassClamp` and `PassFeedback=0.85`: decisions and
output bytes identical to the build of `32aabe0b` on 256 of 256 frames each.

**Gain 0** is the single pass: with pass 2 re-applying at gain 0, all 256 outputs are identical to a tracked one-pass
session.

**Cost and closeness.** GPU time is the median of the whole NR evaluation on full-depth frames. PSNR is the median over
frames 243 to 256 on `x / (1 + x)`, against the chain with every pass real.

| Chain | GPU ms | PSNR against | dB |
|---|---|---|---|
| 1 pass | 2.34 | 2 real passes | 45.0 |
| 2, second re-applied at 0.81 | 2.19 | 2 real passes | 60.1 |
| 2, second re-applied at 1.00 | 2.34 | 2 real passes | 55.5 |
| 2 real passes | 4.33 | | |
| 1 pass | 2.34 | 3 real passes | 40.3 |
| 2 real passes | 4.33 | 3 real passes | 47.6 |
| 3, third re-applied at 0.81 | 4.44 | 3 real passes | 61.5 |
| 3 real passes | 6.48 | | |

The re-apply itself is below the spread between runs. The scene is synthetic and small, so the decibels say which chain
is closer, not what a game will show. The third row from the end uses the spare texture; a four-pass chain mixing model
and re-applied passes with the clamp also ran at full depth.

## Validation

- MSVC Release build: success. Local `OptiScaler.dll` SHA-256
  `76e8c5f0c5dfc8e44afa946c65517e265e2dfbf59c31ee2b14be3a06e8e8508c`; not a CI artifact. The replay table is from the
  build before it (`1d6e1e9e…`); the final one repeated all ten variants above byte for byte.
- Host tier, strict, in two shards: every suite but `lsfg-shader-library`, which fails on this machine because it reads
  the installed Lossless Scaling 3.3 DLL.
- Wine tier: `dlssnr-loopback`, `fg-provider-d3d12`, `fg-inputs-d3d12` and `dx11-scene-transport`.

## Still to do

A game run with two passes, on Proton and on native Windows, on D3D12 and on native Vulkan: picture, frame time, and
ticking and unticking in play.

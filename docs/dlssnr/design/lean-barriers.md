# LeanBarriers — batched resource barriers in the NR passes

`[DlssNr] LeanBarriers`, default false. Opt-in.

## What it does

On, the NR passes merge *adjacent* resource-state changes into one driver call:

- D3D12: adjacent transition barriers are issued as one `ResourceBarrier(count, barriers)` call
  (`retoque/shaders/dlssnr/DlssNr_Dx12_LeanBarriers.h`, `DlssNr::Dx12Internal::BarrierBatch`).
- Vulkan: adjacent image-layout transitions are issued as one `vkCmdPipelineBarrier` call with an
  array of barriers (`TransitionBatch` in `retoque/dlssnr/DlssNrFeature_Vk.cpp`).

Off — the default — every barrier is recorded exactly as it was before this change, one call at a
time, so the default path is byte-identical (invariant 1). The key exists so the user can A/B the
recording-side saving in game.

Ported from wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass, NR v0.10.2 (commit `fbe0009f`, GPL-3.0), which
batches the same way (`BarrierBatch` in its `DlssNr_Dx12_State.h`, `TransitionBatch` in its Vulkan
files). See the FINDINGS in the 2026-12-03 ports scratch (`FINDINGS.md`) for the full site-by-site
mapping.

## Why it is identical

- D3D12 barriers are ordered in the command stream, and a batch is flushed exactly where the last
  gathered transition would have been recorded, with no command in between. One call carrying the
  same ordered transitions is equivalent to the single calls it replaces.
- A Vulkan `vkCmdPipelineBarrier` executes its barrier array in order, as consecutive calls do. All
  of Retoque's `Transition()` barriers use `ALL_COMMANDS` stages and the same read/write masks on both
  sides, so the merged call's stages and masks are exactly the single calls'.

The same resources are read/written, in the same states, at the same points in the stream. Only the
number of driver calls changes.

## What it deliberately does NOT do

- No stage/mask refinement. wilsjo2 also narrows its Vulkan barriers to layout-derived stages and
  access masks (`StageForLayout`/`AccessForLayout`); that changes the synchronisation scope, is not
  provably identical, and is not ported.
- No `skipKeep`. wilsjo2's encode-skip for `colour != output` and its DeferredSr direct-SRV read are
  HLSL/shader changes, out of scope for this key; Retoque already reads the game's colour in place
  (no full-res pre-copy exists here), and the DeferredSr route does not exist in Retoque at all.
- No lifetime, ownership, queue or device-drain changes; `vkDeviceWaitIdle` on slider changes stays
  (RDR2/Enshrouded device-removal history).

## Honest expectation

This is a command-recording saving, not a GPU-time saving: the GPU is told to wait on exactly the
same things, in the same order. No speed-up is claimed without in-game timing; a host build cannot
measure it. GPU timing in game is the user's A/B.

## Tests

`tests/nr-lean-barriers/` checks barrier-list equivalence on the host (lean off == the legacy single
calls; lean on == the same transitions, same order, merged calls). The config key round-trips through
`tests/nr-invariants` (rule 4). D3D12/Vulkan GPU behavior still requires native validation on Windows;
Proton accepting a call is not a correctness oracle.

# Freeing NR's video memory while NR is off ([DlssNr] ReleaseWhenOff)

Status: ported 2026-12-03 from shyvortex-presr's [DlssNr] MemoryRelease work
(ShyVortex/OptiScaler-NR-PreSR-MFG#44, commits `2708b9a6`, `6ce814b5`, `b2d19482`, docs/rules in
`e295b573..0ed52354`; GPL-3.0, the same licence as this fork). Host contracts in `tests/nr-memory-release`;
existing teardown rules are held by `tests/nr-untracked-retire`. **Host evidence only**: not built with MSVC
on this branch, not run on a GPU, in a game, under Proton or on native Windows. D3D12 only; native Vulkan
keeps its generation resident (there is no Vulkan retirement path to reuse for this), and the key has no
effect there.

## Why

Off is not free. Today, turning NR off clears `g_resetOnReturn`/the session marker and nothing else: the
NGX feature and the pass's textures stay in video memory until the process ends, so re-enabling is instant.
In the source report (MWII, RTX 3070 8 GB) that resident memory kept DLSS-G over the driver's VRAM budget,
and Streamline refused frame generation with `eWarnOutOfVRAM` every frame. `ReleaseWhenOff=true` makes
off-while-tight mean "let the generation go".

## The rule (retoque/dlssnr/DlssNr_MemoryRelease.h, pure)

All of these, checked at most once a second while NR is off:

- the key is on (`ReleaseWhenOff=true`; default false — off, nothing about the NR-disabled path changes but
  one config read per off-frame at the D3D12 entry points);
- NR has been off for at least 3 s (`OffDelayMs`), measured on the replay-seam clock — quick hotkey A/B
  toggling never frees, because any frame NR ran on resets the timer (`AdvanceNrClock`, and the re-check
  under the lock);
- something is resident (`g_compose` exists);
- memory is tight: DXGI `QueryVideoMemoryInfo` (local segment of the NR device's adapter — the existing
  `Dx12Internal::VideoMemory`) reports under 1 GiB of headroom (`budget - usage < MinHeadroomBytes`), **or**
  DLSS-G answered its options with `eWarnOutOfVRAM` in the last 10 s. An unknown/failed budget reading never
  frees on its own; the out-of-VRAM note is independent evidence and does.

`eWarnOutOfVRAM` is a warning, not a refusal: Streamline applies the options and returns it on every call while
over the budget (upstream `9a86df4d`), so frame generation keeps running and OptiScaler's own push is sent again
each frame until it ends. The note is recorded where the result arrives: the game's own `slDLSSGSetOptions`
(`StreamlineHooks::hkslDLSSGSetOptions`, in its existing result-recording lambda) and OptiScaler's own
DLSS-G options push (`DLSSG_Common::SetOptions`, which bypasses the hook through the raw export). Results
pass through unchanged; the note is one relaxed atomic store.

## The release (retoque/shaders/dlssnr/DlssNr_Dx12_Lifetime.cpp, `TickNrReleaseWhenOff`)

This is deliberately not a new free path. When the rule fires, under `g_nrMutex` and with `DlssNrEnabled`
re-read after the lock (a mid-frame flip must not retire a live frame's generation):

1. `ParkUntrackedGeneration(false)` — the same whole-generation detach the tracking migration uses, without
   its present-fence upgrade (`requiresPresentFence` stays off). Entries go to `g_nrRetired` stamped exactly
   as a resolution-change or rebuild teardown stamps them: untracked ones on the 32-evaluation countdown
   plus the present-queue fence where one exists; tracked ones on their usage snapshot plus 32 ticks.
   Nothing is freed synchronously; no wait is added on any thread.
2. While the drain is outstanding and NR stays off, each off-frame steps the existing collector
   (`AdvanceNrClock` + `TickNrRetired`) from the same entry points, because nothing else steps it while off.
   The untracked side's present-queue fence is the drain's GPU-completion evidence, and
   `NoteSwapchainPresented` early-returns while NR is off — so its gate now also proceeds while this drain
   is pending (`OffReleaseDrainPending()`). At the default, and whenever no drain is pending, the NR-off
   path of the notifier is byte-identical to before.
3. Re-enabling NR needs nothing new: `EnsureCompose` builds a fresh pass object on the next frame and the
   generation is recreated as the first time; whatever is still draining keeps draining through the normal
   paths (`RetiredCapacity` on admission, the migration's own ticks).

Skipped, with the one-pass rule unchanged: while a tracking transition is pending (that path has already
parked a generation and owns its drain), and while shutting down (`Shutdown` owns retirement then).

### Actor and lock notes

- The tick runs on the present or render thread at the NR-off fast paths of the four D3D12 entry points
  (`RunPresentPass`, `EvaluateAfterUpscale`, `EvaluateAtPresent`'s disabled branch, the before-upscale
  scope's ctor) and the D3D11 scene entry's disabled check. Each holds no other NR lock at that point, and
  the tick takes only `g_nrMutex`; every interior call is one the same lock already guards (pre-scope → NR →
  present-fence leaf order is untouched: `VideoMemory` is already called under `g_nrMutex` by
  `SecondGenerationFits`).
- The tracker resets on any frame NR actually ran on. An enabled window in which no dispatch was reached
  does not reset it; a subsequent off period then measures from before that window. Accepted: that window
  means the pass never ran, and the consequence is only a rebuild cost when toggling under memory pressure.
- A caller holding a shared reference to the pass object while it is parked is refused by the existing
  `this != g_compose.get()` guard in `Dispatch` (`chain-in-flight.md`), never by a new rule here.
- The residual-risk notes of [chain-in-flight](chain-in-flight.md) apply unchanged: the untracked countdown
  plus present fence remains a heuristic (documented), device removal retains rather than destroys, and an
  entry no fence will ever answer is kept, never freed.

## Known limits

- If NR was handed to a competing neural add-on (`YieldToAddons`) while a drain was pending, the notifier's
  hand-over check still wins and the fence stops: the drain then retains rather than frees. Safe; it drains
  if the route resumes ticking while NR is enabled.
- The one-pass live opt-in's "left behind" generation (`s_leftBehind`) stays untouched: no completion rule
  exists for it, and this feature does not create one. Releasing after such a session still frees the
  current generation; the left-behind one is returned at process end as before.
- The pure rule's thresholds are constants, not keys: 3 s, 1 GiB, 10 s, 1 s poll. Making them settings was
  considered and not done; the source work kept them fixed and none of them is a quality trade-off a user
  can judge from the menu.

## Validation

- Host: `tests/nr-memory-release` (pure rule truth table with boundary values, tracker timing incl. quick
  toggles and the unknown-reading rule, out-of-VRAM note semantics, planted mutants on both; config round
  trip; call-site, lock-order and no-new-free-path source guards), then the full host tier.
- Not done here, required before enabling broadly: MSVC build; a game seeing `eWarnOutOfVRAM` clear after
  the release on an 8 GB class card; Proton and native Windows (CLAUDE.md: Proton is not a D3D12 oracle);
  quick-toggle behaviour on the hotkey.

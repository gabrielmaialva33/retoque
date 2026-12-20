# What `WorkingScale=auto` means, per GPU

Status: **implemented, measured on one card below Ada.** See the [cost measurements](model-cost-across-architectures.md)
and the separate [hardware and driver requirements](../../hardware-support.md).

## The problem

`[DlssNr] WorkingScale=auto` meant 1.0 on every card. On the one card below Ada this project has
measured, an RTX 3060, that is 53.3 ms for the model at 1920x1080 and about 90 ms at 2560x1440 by
the two-point fit. The pass alone caps the game near 19 fps at 1080p. Anyone who installs a release
on an RTX 20 or 30 card and switches the pass on starts there, before they find the slider.

## What changes

`auto` now stands for a value that depends on the GPU the pass runs on:

| GPU | auto |
|---|---|
| Ada and later (RTX 40, 50) | 1.0, as before |
| Turing and Ampere (RTX 20, 30) | 0.5 |
| Eligible, cost tier unknown | 1.0 |

There is no new key. An explicit `WorkingScale` wins everywhere, as it always did.
`RRWorkingScale` was not touched at first (a flat 0.5 on every card). Since 2026-11-01 its `auto`
follows the same table; see [below](#rrworkingscale-follows-the-same-rule-2026-11-01).

The key is now declared `SoftDefault`. Under the ordinary rule, a value equal to the declared default
of 1.0 is saved back as `auto`, which was harmless while auto was 1.0 everywhere. On a card where
auto is 0.5, an explicit 100% would have silently turned back into 50% at the next save.

## Why 0.5

It is the half-scale point that was measured below Ada. On the 3060, 960x540 cost 16.8 ms against
53.3 ms at full scale, 68% less. Subnautica 2 on the same machine measured 18.7 ms at 0.5.

The measured 25x per-pixel difference compares one RTX 3060 and one RTX 4090, with different
operating systems and drivers. It is not a performance ratio for whole GPU generations.

It is also where the rest of the defaults already sat at the time. `RRWorkingScale` defaulted to 0.5, and the
default enlargement (`Transfer=1`, matched residual) is the one that removes the colour shift at 50%.

A value chosen to hit a pixel budget, dependent on the output resolution, was considered and left out.
It would turn a line through two points into a law. A flat 0.5 is only what was measured.

## What it does not do

It does not guarantee a usable frame rate. 16.8 ms is a whole 60 fps frame, and Subnautica 2
ran at about 19 real fps with the pass on at 0.5. That is a cost observation, not an architecture
requirement for every model.

It also does not say what 0.5 costs in image. One outside measurement points the other way, and it is open here
(2026-10-29). The Universal MFG Unlocker v1.7.0 (`dashdogy/RTX40MFG-Unlock`, MIT, `b97deee`) floors its own
automatic scale at 75 %, and gives the reason in `source/native/dlss5_auto.h:27-30`. In their provider A/B at
1080p (their #692), 75 % kept 61.5 % of DLSS 5's change and 22.9 % of its fine detail, while 50 % kept only 41.1 %
and 8.5 %. That is their claim: the card, the model build and the metric's definition are not in the header, and
nothing here has reproduced it. Another session is measuring retention against scale with the offline replay
([offline-replay.md](offline-replay.md)). Until those numbers are in, auto stays at 0.5 on RTX 20/30, and this note
does not choose between cost and detail.

## `RRWorkingScale` follows the same rule (2026-11-01)

`[DlssNr] RRWorkingScale=auto`, the model's scale on the ray-reconstruction route, was a flat 0.5 on every card.
It uses the same adapter-specific scale as `WorkingScale`: **1.0 on Ada and later or an unknown cost tier,
0.5 on Turing and Ampere.** The renderer passes its own automatic scale to `DlssNr::RRWorkingScale`; the key is
`SoftDefault` for the same reason as `WorkingScale`, and the RR slider gained the same "(auto)" reading and **Auto**
button. An explicit value wins, as before.

Why the flat 0.5 was dropped on Ada. It was chosen on cost with model 310.8, where 1.0 cost 6.36 ms at 3440x1440 on
the 4090 against 2.90 ms at 0.5 ([model-cost-vs-working-scale.md](model-cost-vs-working-scale.md)). Model 310.9.16
costs 3.63 ms at 1.0 and 1.73 ms at 0.5 on the same machine (578 and 313 MiB of model VRAM). In exchange, 0.5 kept
0.42 of the fine detail of 1.0 on a replayed after-RR clip, and 0.75 kept 0.72
([working-scale-detail-retention.md](working-scale-detail-retention.md)). The user chose full resolution on Ada,
which is also what `WorkingScale=auto` already gives there.

What it costs and what it does not settle:

- **Ada with `ApplyAfterRR=true` and `RRWorkingScale=auto` pays about +1.9 ms per frame** (4090, 3440x1440,
  310.9.16) and +265 MiB. With a 310.8 model it is about +3.5 ms. The route itself stays opt-in: `ApplyAfterRR`
  defaults to false.
- **RTX 20 and 30 do not change**: auto is still 0.5 there.
- A config saved before this change with the old default 0.5 wrote `auto`, not 0.5, so such an ini now gets 1.0 on
  Ada. Set `RRWorkingScale=0.5` to keep the old cost.
- The adapter log identifies both overrides; the RR working size is in the `DLSS-NR working size:` line.
- Not measured on a card below Ada on this route, and no image-quality judgement beyond the retention note above.

## Which GPU, and how it is identified

**The adapter of the device the pass records on**, not IdentifyGpu's "primary GPU". A machine with a
display GPU and a separate render GPU is exactly where those two differ. The one Ampere machine this
project has seen is one: an RX 570 drives the display and the 3060 renders.

- **D3D:** match the device's nonzero LUID against `IdentifyGpu` first. DXVK and vkd3d-proton
  may assign different LUIDs to one adapter. Only on Wine/Proton, if that LUID is absent from the
  list and the **only hardware adapter** is NVIDIA, check that adapter and log the inference.
  Neither a zero LUID nor a miss on a hybrid desktop permits guessing. A match to a software
  adapter is a refusal, not a miss.
- **Vulkan:** use the unspoofed physical device. A unique PCI vendor/device match can supply
  architecture data. If the pair is absent or ambiguous, use the physical device's own identity;
  there is no fallback to another NVIDIA card.

The D3D cache holds the last LUID and its decision under one lock; enumeration runs outside the lock
because it can re-enter hooks. Vulkan caches the physical and logical device together per route.
Each renderer uses its own decision. The last published observation is for the menu, not authorization.

**By NVAPI architecture id, not by PCI device-id ranges.** IdentifyGpu already asks NVAPI. The 3060's
session log reports `arch=0x170`, which is `NV_GPU_ARCHITECTURE_GA100`: NVAPI uses one id per
generation, whatever the die (GA102 and GA104 are implementations under GA100 in `nvapi.h`, as the
AD10x dies are under AD100). The two generations are named one by one, `== TU100 || == GA100`, not
given as a range below Ada. The ids rise by generation, but Hopper (GH100, 0x180, with FP8 tensor
cores) sits between Ampere and Ada, and a range would catch it.

The earlier note read `0x160` "on an RTX 5090" in Feeder's `feed_opti.h` as evidence against that
order. It is not evidence. That value is the `MinHWArchitecture` the driver returns for the
SuperSampling requirements query: the oldest architecture DLSS accepts, which is Turing. It is not the
card's architecture. The note is corrected.

Device-id ranges drift and overlap. The 0x2200–0x25BF range an earlier draft called "Ampere" also
contains the H100 (0x2330). It also leaves out Ampere laptop parts above 0x25BF.

**Missing or misleading architecture.** After the hardware check, `AdapterHint` can select 0.5
for a recognized GeForce RTX 20/30 name or the known GA106 device `0x2504`, even without NVAPI.
This is a cost hint only: it cannot turn an unidentified adapter into an eligible one, change the
architecture exposed to the game, or grant frame-generation support.

## Turing is inferred, not measured

Nothing below Ada except one Ampere card has been timed. Turing has no FP8 tensor cores either, and
its tensor cores are a generation older. Nothing suggests it would be cheaper per pixel than Ampere.
Turing is included on that reasoning, and the reasoning is named here so the first Turing measurement
can overturn it.

## Invariants

- **Default-identical** (DEVELOPMENT.md rule 1) holds on Ada and later, on an unknown cost tier, and
  for any explicit `WorkingScale`. On RTX 20 and 30 with `auto` the default moves on purpose; that is
  the change.
- **One quantity, one control.** One key. The menu slider shows the scale the pass will actually use.
  While it is `auto` the value reads "(auto)", so a slider at 50% on a card nobody set to 50% says
  why. Moving it writes an explicit value, as before. An **Auto** button next to it clears that value.
  It appears only while there is a value to clear, because auto differs per GPU and so is not just
  another percentage on the slider.
- **Config round-trip.** No key was added.

## How to check it

Example adapter decisions (values depend on the reported device):

```
DLSS-NR: WorkingScale=auto is 0.50 on NVIDIA GeForce RTX 3060 (10DE:2504, architecture 0x170); WorkingScale=auto, RRWorkingScale=auto
DLSS-NR: WorkingScale=auto is 1.00 on NVIDIA GeForce RTX 4090 (10DE:2684, architecture 0x190); WorkingScale=explicit, RRWorkingScale=auto
```

The first number is the automatic choice, even when a setting is explicit. Confirm the effective
size with `DLSS-NR working size:` on D3D12. Before a render device is seen, the menu's automatic
value is 1.0. Host [adapter cases](../../../tests/nr-driver-gate/adapter_cases.h) cover concurrent
lookups, translation-layer mismatches, mixed GPUs and independent overrides, not image quality.

## Foreign-loader architecture correction (2026-11-18)

`dlssg_for_sm86` can report Ada through NVAPI on an RTX 3060, which made `auto` choose 1.0.
The Retoque-only resolver in `retoque/gpu/NvidiaArchitecture.h` now demotes that reported architecture
using PCI device `0x2504` or a recognized GeForce RTX 20/30 adapter name. It never promotes a reported
ID, including zero; unknown hardware keeps the previous answer. It leaves NVAPI and IdentifyGpu's
cache untouched. NR and RR share the corrected scale; explicit scales still win.

The same resolver feeds the MFG probe and automatic Ada kernel gate, with one mismatch log per
process. Host regression coverage is in `tests/mfg-probe`; Windows build and real loader sessions
remain unverified by that suite. The app also proposes explicit `WorkingScale=0.5` for RTX 30 with
sm86 installed when the key is absent/auto, preserving any explicit user value.

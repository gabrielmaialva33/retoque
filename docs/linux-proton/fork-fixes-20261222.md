# Four fixes from the 2026-12-22 fork review

Branch `fix/fork-review-four`, from `c706a2c1`. All four were found by reading other forks against ours; none was seen
failing in a game. The reference commits are GPL-3.0.

| Fix | Was | Reference |
|---|---|---|
| Vulkan Anti-Lag | A game that recreated its device without `VK_AMD_anti_lag` kept the first device's `vkAntiLagUpdateAMD` | Upstream `ce7aba6e`, half lost in merge `0749efaf`; F5 `4253511d` |
| Menu window | The fork's lease refused a parent window while its child presented | F5 `434004fd`; [design](../dlssnr/design/menu-status-owner.md#one-rule-since-2026-12-22) |
| Streamline load | `LoadStreamline` had no lock; `EnableChecks` ended the wrong owner's skip | ShyVortex `f9fb27f7`; the owner bug is also in upstream |
| DLSS create parameters | `FreeMemOnReleaseFeature=1` and null allocator callbacks stayed in the game's block | F5 `f3b21db7`; also in upstream |

Two differ from their reference. Upstream clears the Anti-Lag pointer whenever a device lacks it; ours keeps one that an
overlapping or nested create captured meanwhile, which `vk-create-contract` already required. ShyVortex locks the load
with `_initMutex`; ours has its own mutex, so the menu does not wait for `slInit`.

## When NGX reads the values

Restoring the block is only safe if NGX no longer needs the values once the feature exists, otherwise the memory of
released features piles up again (`5d1b3f48`). NGX was called directly, without Retoque, through a parameter block that
records every read, on 2026-12-22: RTX 4090, driver 620.85.02, Proton Experimental, D3D12, 2560x1440 to 3840x2160, five
create/evaluate/release cycles per row.

| `FreeMemOnReleaseFeature` at create, then at evaluate | DLSS, video memory after release | Ray Reconstruction |
|---|---|---|
| 1, 1 | 181 MiB | 143 MiB |
| 1, 0 | 181 MiB | 143 MiB |
| 0, 1 | 583 MiB | 1030 MiB |
| 0, 0 | 585 MiB | 1032 MiB |

Every read of the flag and of the callbacks happened during the create, one per create. The value at evaluate changes
nothing. Limits: one version of each library (both 310.9.16), D3D12 only. D3D11 and Vulkan use the
same restore and were not measured.

## Validation

- MSVC Release build: success. Local `OptiScaler.dll` SHA-256
  `d1d88e9e3ed86951d53f94e9d5aec970698fd51200212e7a6b71d3d7e132d91f`; not a CI artifact.
- Host tier, strict, in two shards: 179 of 180 passed. `lsfg-shader-library` fails on this machine because it reads the
  installed Lossless Scaling 3.3 DLL. Each fix has a case that fails without it.
- Wine, with the DLL above: `dlssnr-loopback` (five DLSS creates, 3126 evaluates), `fg-provider-d3d12` (real DLSS-G),
  `fg-inputs-d3d12` and `dx11-scene-transport` passed.
- Not run: any game; an AMD GPU, which the Anti-Lag fix needs; a game with a second window.

# Linux/vkd3d-proton D3D12 CuModule bridge for DLSS-G (2026-12-03)

Ported from [ShyVortex/OptiScaler-NR-PreSR-MFG](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG)
commits `bfa82319` (bridge, interface-ID policy, hook), `1f34429a` (config gate, launch-failure
throttle), `1e125a41` (`[DLSSG] LinuxCuModuleBridge`, failed-launch logging) and `3044fed1`
(per-HMODULE twin indexing), GPL-3.0 like Retoque. The kernel retargeting is adapted from
[dniminenn/dlssg-open](https://github.com/dniminenn/dlssg-open) (MIT, packaged as
[Licenses/dlssg-open_LICENSE.md](../../Licenses/dlssg-open_LICENSE.md)). The source fork's analysis
lives in its `docs/issues/FG/FG-LINUX-DLSSG-CUMODULE-BRIDGE.md` (read at `1f34429a`); Retoque's
version of that document is this one.

**Host evidence only: no MSVC build, no GPU run, no game run, no Proton run of this port.** The
source fork measured the equivalent code in games (their document, section 6): Witcher 3, Cyberpunk
2077, Metro 2033 Redux and TLOU2 under several Proton builds, RTX 3080 Ti (Ampere), with 22k+
evaluates and 1M+ chain launches without a failed launch on working Proton builds, and a documented
winevulkan hang on one Proton-CachyOS build that reproduces without the bridge. Those runs are
another mod's binaries; they inform the port but are not Retoque evidence.

## What it does

dxvk-nvapi (checked v0.9.3 by the source fork) does not implement the NVAPI D3D12 CUDA-module
functions: `NvAPI_D3D12_CreateCuModule`, `CreateCuFunction`, `LaunchCuKernelChain(Ex)`,
`DestroyCuModule`, `DestroyCuFunction`. Under Proton, DLSS-G 310.9 probes `CreateCuModule`, gets
nothing, and its feature-11 creation fails with `0xBAD00002`. Retoque's D3D12 NGX features that work
today under Proton (DLSS SR/RR and the DLSS-NR model) instead arrive through the cubin functions
dxvk-nvapi does implement on top of vkd3d-proton's `ID3D12DeviceExt` / `ID3D12GraphicsCommandListExt(1)`
(`VK_NVX_binary_import`) — the IDs the kernel-profiler interception note in
[dlssnr/design/vit-skip.md](../dlssnr/design/vit-skip.md) already observed (`LaunchCubinShader`).
Consistent with that, the source fork documents that once the CuModule functions exist, NGX switches
to the CuModule path for DLSS SR too (their section 5).

With `[DLSSG] LinuxCuModuleBridge=true`, on an NVIDIA GPU under Wine with vkd3d-proton:

- the CuModule calls are answered by the bridge (`retoque/nvapi/NvApiCuModuleBridge.cpp`):
  `CreateCuModule` keeps the blob, `CreateCuFunction` creates one vkd3d cubin shader per kernel,
  `LaunchCuKernelChain(Ex)` launches through `LaunchCubinShader(Ex)` (dynamic shared memory needs
  `ID3D12GraphicsCommandListExt1`), and the destroys map onto vkd3d's;
- on RTX 20/30 (or a forced `DXVK_NVAPI_CUBIN_RETARGET_SM`), the cubin calls are additionally
  wrapped: PTX fatbins are rewritten to the card's SM (`RetargetFatbin`), and raw ELF cubins above
  the target get a matching `sm_NN` twin substituted from the loaded `nvngx_dlssg.dll` /
  `nvngx_dlss.dll` (`SubstituteCubinTwin`, both from dlssg-open).

## Why the default is off, unlike the source fork

The source fork ships auto=on. Retoque's condition for auto-on was: the gate must be provably inert
where the real NVAPI answers. That holds for the CuModule half
(`ShouldProvideCuModuleBridge` refuses any non-null real function) but not for the cubin-retarget
half: by design `ShouldWrapCubinShaders` wraps functions the real NVAPI *does* answer — every
`CreateCubinComputeShader*` from NGX on Turing/Ampere under Proton, including the DLSS SR/RR/NR
paths that work today without any bridge. The source fork's own record shows 8 PTX fatbin entries
retargeted in a working DLSS SR game. Since an auto-on bridge would silently change a working path,
`LinuxCuModuleBridge` defaults to off (auto = unset = off; `CustomOptional<bool>
FGDLSSGLinuxCuModuleBridge { false }`). Enable it for a game whose DLSS-G creation fails with
`0xBAD00002` under Proton; the change applies at the next NVAPI query, so a restart is required.

## Coexistence contracts (Retoque-specific)

1. **Only where the real NVAPI has no answer.** `hkNvAPI_QueryInterface`
   (`OptiScaler/nvapi/NvApiHooks.cpp`) first calls the real `o_NvAPI_QueryInterface`, then asks
   `NvApiCuModuleBridge::TryResolveInterface` with that answer. The bridge answers a CuModule ID only
   when the real pointer is null; a future dxvk-nvapi implementing those calls, or the Windows
   driver, always wins. Native Windows behaviour is unchanged (the environment gate exits first).
   Known boundary, carried from the source design: the gate is per-ID — an NVAPI that answered only
   *some* of the six CuModule calls would mix handles between the real driver and the bridge. No
   such NVAPI is known (dxvk-nvapi has none, the Windows driver has all); a partial future
   implementation would need this revisited.
2. **The NR kernel profiler still wraps.** Whichever function wins for
   `CreateCuFunction`/`DestroyCuFunction`/`LaunchCuKernelChain` is returned through
   `DlssNr::KernelProfile::WrapNvapi`, so with `[DlssNr] KernelProfile` on, the profiler keeps its
   interception when the bridge supplies the function under Proton (before this port there was no
   such function on Proton at all: NGX used the cubin path, invisible to the profiler, matching the
   unverified note in vit-skip.md). Source guards: tests/fg-cumodule-bridge case 9.
3. **MFG unlock and Proton provider redirect are orthogonal and unchanged.** The provider redirect
   (`retoque/framegen/dlssg/ProtonDlssgProvider.h`) decides *which nvngx_dlssg.dll image* loads (the
   game's newer 310.9 copy over the driver's Wine 310.2.1, when `AdaMfgUnlock` and
   `AdaPreferGameProvider` apply); the bridge operates at the NVAPI boundary below whichever image
   loads. `MfgUnlock.cpp`'s arch-gate and Blackwell-kernel patches target the provider in memory and
   do not touch NVAPI. The bridge's twin index reads whichever `nvngx_dlssg.dll` module is loaded —
   after the redirect, exactly the provider that generates frames — and the index is per-HMODULE,
   so a provider that loads late is still indexed. The unlock's multiplier work does not depend on
   which kernel-delivery path (CuModule vs cubin) NGX picks.
4. **Environment identification** uses Retoque's fields (`State::isRunningOnLinux`,
   `gpu.d3d12IsVkd3dProton`, `VendorId::Nvidia`), where the source fork used its `usesVkd3dProton` —
   renamed here.
5. **The source's Streamline RSYNC log throttle is deliberately not ported**: Retoque's
   `[Sl] LogRepeat`-style filter (tests/sl-log-repeat) already covers those lines generically.
6. **Lifetime.** The bridge mirrors NVAPI semantics: a CuModule handle is a bridge-owned heap blob
   freed by the provider's own `DestroyCuModule`; a CuFunction handle is vkd3d's
   `D3D12_CUBIN_DATA_HANDLE`, destroyed only when the provider calls `DestroyCuFunction`. Nothing is
   freed eagerly, and nothing Retoque-owned is freed on device loss — same contract as the native
   driver's, inherited from the source design.

## Configuration and observability

- `[DLSSG] LinuxCuModuleBridge` (auto = off), declared/read/saved/shipped; restart-scoped.
- `DXVK_NVAPI_CUBIN_RETARGET_SM=0` disables retargeting (the bridge then serves native-SM cubins);
  `10..99` forces a target SM. Auto: Turing 75, Ampere 86, Ada/Blackwell 0 (off).
- Failed kernel launches log kernel index, grid, block, shared memory, Ext/Ext1 path and HRESULT,
  throttled to the first five, then 10, 100, 1000, ...
  (`NvApiCuModulePolicy::ShouldLogLaunchFailure`). The silent `NO_IMPLEMENTATION` paths (device
  without `VK_NVX_binary_import`, command list without `ID3D12GraphicsCommandListExt(1)`) log once.

## Evidence

- Host suite `tests/fg-cumodule-bridge` (PASS, 9 cases): retarget policy, fatbin/ELF rewrites over
  synthetic binaries, environment gating, interface IDs cross-checked against the vendored
  `external/nvapi` interface table, config round trip with default off, throttle, gate placement,
  per-HMODULE twins, hook coexistence. Policy mutants (gate removal, default flip, profiler bypass)
  are killed.
- Not verified: MSVC build, any GPU run, any game run, stock 310.9 DLSS-G feature-11 creation and
  generated frames under vkd3d-proton, `AdaPreferGameProvider` on/off and `AdaMfgUnlock` on/off in
  combination with the bridge, native Windows unchanged behaviour in a binary. The source fork's
  Proton-build notes (their section 7: Wineland/Salkim and GE-Proton10+`nvml=d` worked; one
  Proton-CachyOS 11.0 build hangs in winevulkan without the bridge involved) are the best current
  hint for which Proton to test first.

# fg-cumodule-bridge

Host suite for the Linux/vkd3d-proton D3D12 CUDA-module bridge for DLSS-G
(`retoque/nvapi/NvApiCuModuleBridge.{h,cpp}`, `NvApiCuModulePolicy.h`; design and coexistence
contracts in [docs/linux-proton/cumodule-bridge-20261203.md](../../docs/linux-proton/cumodule-bridge-20261203.md)).
Ported from ShyVortex/OptiScaler-NR-PreSR-MFG's `tests/nvapi_cumodule_bridge_unit.cpp` at `1e125a41`
(GPL-3.0), extended with Retoque's coexistence cases.

The policy header is stdlib-only and compiled straight from production with the host g++ under
ASan/UBSan. The Windows-only bridge implementation and the hook call site are checked as text for
the wiring that cannot execute on the host.

## Cases

1. Target-SM resolution: Turing/Ampere auto-detect, Ada/Blackwell off, `DXVK_NVAPI_CUBIN_RETARGET_SM`
   overrides.
2. Environment gating: the bridge never shadows a real NVAPI answer, never activates on Windows,
   without vkd3d-proton or off NVIDIA; the cubin wrapper additionally requires a real function to
   wrap and a non-zero target SM.
3. Fatbin PTX retargeting `sm_89 -> sm_86` over a synthetic fatbin: idempotent, and fully off at
   target SM 0.
4. Raw CUDA ELF cubin twin indexing/matching and `.nv.shared` propagation over synthetic cubins.
5. Interface-ID classification, cross-checked against the vendored
   `external/nvapi/nvapi_interface.h` name/id pairs (requires the `external/nvapi` submodule).
6. `[DLSSG] LinuxCuModuleBridge`: declared with default **false**, read, saved, shipped in
   `OptiScaler.ini` and documented in `Config.md` (Retoque's default, unlike the source fork's
   auto-on).
7. Launch-failure log throttle: first five failures, then only 10, 100, 1000, ...
8. Bridge wiring: the config gate sits after the interface-ID test and before both branches, every
   failed launch goes through the throttled logger, and the twin index is per-HMODULE.
9. Hook coexistence: `NvApiHooks::hkNvAPI_QueryInterface` consults the bridge exactly once, after
   the real query, and returns the possibly-bridged provider through
   `DlssNr::KernelProfile::WrapNvapi`, so the NR kernel profiler keeps wrapping whatever function is
   used.

The behavioral cases reject the policy-level mutants directly (flipped gates, off-by-one throttle,
changed constants, wrong IDs); the source guards reject wiring mutants (gate before the ID test,
bridge consulted instead of the real NVAPI, profiler bypassed).

## Run

```bash
python3 tests/fg-cumodule-bridge/run.py
```

Writes nothing and runs no game, DLL, vkd3d-proton or GPU. A PASS does not qualify any rendering,
pacing or driver behaviour; stock-310.9 DLSS-G feature creation under Proton remains game-side
evidence, pending per the design record.

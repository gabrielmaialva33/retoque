# sm86 coexistence

`python3 tests/fg-sm86-coexist/run.py` compiles production slices under ASan/UBSan. It runs
`Util::FindFilePath` with real temporary directories and a fake config/state, including the Unreal
root and extended Plugins searches. Private SR, RR and FG copies must not supply or shadow game
providers, including in the fixed `DLSS*` fallback. Direct files, lookalike names, custom provider
isolation and the local Streamline output exception keep their existing behavior. A mutant that
reopens the private subtree must compile and fail the intended check.

The D3D12 fixture compiles the coexistence implementation, the entry to `TryCreateOptiFeature`,
the feature registry, native create/release and the native and wrapped NR dispatches. It checks
late backend detection (never just the INI), original parameters and callbacks, failed creates
without retry, and exceptions for other providers and upscaler-driven FG.

Native RR and FG get **different handles both numbered 1**, in both creation and release orders.
Only the upscaler reaches NR. FG cannot erase RR geometry, a failed release leaves RR usable,
and FG telemetry times out after six base evaluations even if the FG handle was released.
Plain SR is a separate control with a synthetic OptiScaler ID before, during and after FG.
Mutants reintroduce numeric-ID aliasing and unconditional geometry removal.

Source checks pin FG routing and `[DLSSD] Sm86Passthrough` wiring.
The real `GetArchInfo` query branch must return the proxy's function unchanged even before the
backend loads; a provider missing either marker keeps the usual wrapper. `auto` and `true` allow
the conditional routes; `false` restores both wrappers on the next launch.

Host only: synthetic files, no Windows loader, mod, NGX, driver or GPU.

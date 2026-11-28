# Streamline DisableOTA ordering (`hkslInit`)

Run `python3 tests/sl-disable-ota/run.py` on the host with `g++`.

`[NvApi] DisableOTA` (and any per-game default using `GAME_SETTING(DisableOTA)` in `OptiScaler/misc/GameConfigs.cpp`)
tells `StreamlineHooks::hkslInit` to clear `sl::PreferenceFlags::eAllowOTA` and
`sl::PreferenceFlags::eLoadDownloadedPlugins` before forwarding to `o_slInit`. Previously, `hkslInit` returned early
to keep `localFeaturesToLoad` in scope whenever `activeFgInput == FGInput::DLSSG` or
`activeFgOutput == FGOutput::DLSSG`, bypassing the `DisableOTA` block below it (ported after Syncher-source,
`wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass` PR #141 / `a8a7a950`, GPL-3.0; upstream issue #1180).

## What this suite exercises

- **Production `hkslInit` slice under ASan/UBSan:** compiles the verbatim `StreamlineHooks::hkslInit` body,
  `CustomOptional` and `DisableOTA` from `OptiScaler/Config.h`, `FGInput`/`FGOutput` from `OptiScaler/State.h`, and
  `Setting`/`GAME_SETTING(DisableOTA)` from `OptiScaler/misc/GameConfigs.cpp` against the Streamline SDK headers.
  Runs the Cartesian product of `DisableOTA` (`false`, `true`), every `FGInput`, every `FGOutput`, and six incoming
  `sl::PreferenceFlags` masks, plus volatile per-game defaults vs. explicit INI overrides and the `NvngxFG` local
  `streamline/` plugin replacement branch combined with `FGOutput::DLSSG`.
- **Mutation controls:** seven C++ runtime mutants (including moving the `DisableOTA` block back after the DLSS-G
  early return, clearing only one of the two flags, clearing unconditionally or never, keeping `kFeatureDLSS_G`, and
  stripping only for `FGInput::DLSSG`) must compile and fail; seven source-guard mutants across `Streamline_Hooks.cpp`,
  `Streamline_Proxy.h`, `Config.cpp`, `OptiScaler.ini` and `GameConfigs.cpp` must also fail.

## Coverage limits

Host contract only: does not load `sl.interposer.dll`, NVIDIA's OTA plugin manager, Detours or a game, and does not
verify driver DRS overrides on native Windows or Proton.

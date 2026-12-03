# HAGS off with a DLSS-G MFG unlocker: warn, don't spoof

Status: implemented and host-tested, 2026-12-03. The warning has not yet been confirmed in a real Windows
game with HAGS off; that remains a native-Windows validation item. Adapted from
shyvortex/OptiScaler-NR-PreSR-MFG PR #46 (GPL-3.0), commits `dd8eb5a4`, `020c9bc0` and `1c055ef2`, which
credits DLSS Unlocked #76 (Resident Evil Requiem).

## What

DLSS Frame Generation needs Windows hardware-accelerated GPU scheduling (HAGS). With it off, a game can hide
DLSS FG or crash when it is turned on. Retoque already spoofs HAGS (`[Spoofing] SpoofHAGS`, the D3DKMT WDDM
2.7/2.9 caps in `OptiScaler/hooks/Gdi32_Hooks.h` and the `HwSchMode` registry read in `Advapi32_Hooks.h`),
but the spoof only changes what the game reads: the MFG unlockers run the real DLSS-G runtime, which the spoof
cannot turn on. A warning is the right fix, not more spoofing.

Retoque now reads the real HAGS state at startup in `getGpuInfo` through the D3DKMT trampoline
(`o_D3DKMTQueryAdapterInfo`), so the spoof is never mistaken for HAGS being on, and always logs it as
`HAGS (hardware-accelerated GPU scheduling): on / off / not supported / unknown`. The pure rules live in
`retoque/framegen/dlssg/HagsPolicy.h`; the Windows read lives in `OptiScaler/dllmain.cpp`.

## When it warns

`HagsPolicy::ShouldWarn` warns only on Windows, only when the state is known off or not supported, and only
while a DLSS-G MFG unlocker is driving the real DLSS-G runtime (`MfgUnlockerActive` in `dllmain.cpp`):

- Ada MFG unlock (`[DLSSG] AdaMfgUnlock`, `retoque/framegen/dlssg/MfgUnlock.cpp`), or
- the sm86 / RTX 20-30 route: the game's real DLSS-G (`FGNvngxReplacement=None`) with a count override
  (`[DLSSG] OverrideInterpolationCount`, the "Override DLSSG Ratio" menu).

Wine/Proton has no HAGS, so nothing is read, warned or hidden there (`State::isRunningOnLinux`).

## Menu choice: grey, don't hide

ShyVortex hides the unlocker sub-blocks while the warning shows. Retoque's frame generation menu has no
single "DLSS Multi-Frame Generation" section, and hiding would also block switching from real DLSS-G to a
FSR3 replacement (the useful fallback when HAGS is off). So Retoque shows the amber warning and greys only the
two MFG controls — the `Override DLSSG Ratio` slider and the `DLSS-G preset` combo — leaving every saved value
untouched.

## Verification

`tests/hags-warning` compiles the pure rules under ASan/UBSan, breaks each rule once and requires the mutation
to fail, and reads the wiring off the source (trampoline over the export, WDDM 2.7 caps, NVIDIA adapter, closed
handle, Windows-only read, always logged, warned through `ShouldWarn`, menu warning and greying, `SpoofHAGS`
default unchanged). Not yet confirmed in a game on native Windows.

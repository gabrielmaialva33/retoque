# HAGS warning for the DLSS FG / MFG unlockers

Run `python3 tests/hags-warning/run.py` on the host with g++.

DLSS Frame Generation needs Windows hardware-accelerated GPU scheduling. With it off a game can hide DLSS FG or
crash when it is turned on (Resident Evil Requiem, ShyVortex/DLSS-Unlocked#76), and OptiScaler's `SpoofHAGS` only
changes what the game reads: it cannot turn HAGS on for the real DLSS-G runtime the unlockers use. So Retoque reads
the real state at startup through the D3DKMT trampoline (never the spoofed export), logs it, and warns while a
DLSS-G MFG unlocker is driving the real runtime. Adapted from ShyVortex/OptiScaler-NR-PreSR-MFG PR #46 (GPL-3.0),
commits `dd8eb5a4`, `020c9bc0` and `1c055ef2`.

The runner compiles the pure rules in `retoque/framegen/dlssg/HagsPolicy.h` under ASan/UBSan and checks every
input of the decision (HAGS on, off, unknown/query failure, Wine, no unlocker), then breaks each rule once and
requires the mutation to fail. The wiring is read off the source: `getGpuInfo` prefers the trampoline over the
hooked export, reads the WDDM 2.7 caps of the NVIDIA adapter, closes the handle, stays off on Wine, always logs
the state and warns through `ShouldWarn` with Retoque's unlocker gate (Ada MFG unlock, or the sm86/RTX 20-30 route
of real DLSS-G plus a count override). The frame generation menu shows the amber warning and greys the count
override and the Ada preset with the saved values untouched; `SpoofHAGS`'s default is unchanged.

It does not run Windows, NGX or a game: that the real HAGS state matches the driver's and that the warning fires in
a real title with HAGS off remain to be confirmed on native Windows.

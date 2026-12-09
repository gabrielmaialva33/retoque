# DLSS-G option caching

Run `python3 tests/fg-dlssg-options/run.py` on the host with g++.

The runner compiles production `DLSSG_Common::SetOptions` and `TargetCount`, its cache declarations,
`StreamlineHooks::applyMenuDlssgInterlock`, and the three Config FG enable/follow-game
methods with real `CustomOptional`, FG enums and Streamline SDK option types under
AddressSanitizer and UndefinedBehaviorSanitizer. Only configuration, menu visibility,
marker/generation observations and SDK exports are fake; the exports retain their
arguments and can return transient errors.

Fourteen cases cover successful duplicate suppression, independent DLSS-G and Reflex
retries after failure, external option generation changes (including failures during
those resends), the MFG eOff/eOn transition, retries of a rejected eOff, reversal to
the previously cached multiplier before resuming, count changes during failed
transitions, the menu during MFG restart, opening/closing the menu, custom-provider
live count updates and their retries, dynamic targets, Reflex boost and API-specific
marker handling. The failure cases
catch caches populated before the SDK accepts their values: a failed call must be
retried next frame, and a successful retry must then suppress duplicates.

Two additional cases cover FG enablement: 48 matrix combinations of ForceDMFG on/off,
FGEnabled on/off/auto, DLSS-G/FSR FG output and four input/game contexts (non-DLSS-G,
Streamline 1, Streamline 2 game off/on); and persistent/volatile hotkey-style off/on
transitions with the real config value persistence. Explicit off must win over ForceDMFG,
while auto preserves forced DMFG. The existing dynamic-target case checks that the
production options still request `eDynamic`. These cases do not run the menu itself.

To reproduce the regression against the pre-fix Config implementation:

```bash
python3 tests/fg-dlssg-options/run.py --baseline-config 883633be
```

The baseline must fail the four forced-DLSS-G/explicit-off matrix rows and the volatile
off transition; the remaining thirteen cases pass. This switch only replaces Config.cpp
with the pinned source and leaves the worktree untouched.

This validates host policy and SDK arguments. It does not execute Streamline plugins,
NvAPI, Vulkan/D3D12, GPU interpolation or real-game pacing.

# XeFG foreign presents and COM identity

## Sources and scope

Ported as one behavior change from ShyVortex/OptiScaler-NR-PreSR-MFG `a6d850b8` and `2bf350c0`, which in turn
credits wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass `f590c707`. ShyVortex's issue record reports that an old XeFG
swapchain reached the FG present hook and caused another dispatch, V-Sync override and limiter sleep. The follow-up
records Lost Soul Aside presenting the registered swapchain through a different interface pointer, so a raw-pointer
check passed every present through and XeMFG generated nothing.

The policy lives in `retoque/hooks/FgForeignPresentPolicy.h`; `FGHooks::FGPresent` is only its call site. It applies
only with XeFG output and outside shutdown. DLSS-G, FSR-FG and XeFG's own internal-present skip paths do not change.

## Decision and placement

- Distinct pointers are the same object only when their `IUnknown` identities match. A failed query never matches;
  nothing registered never matches. A successful alias is cached by registered pointer, so a new registration does
  not inherit it. The cache is per thread, avoiding a new lock or cross-thread alias state in the present path.
- Shutdown and a foreign XeFG present return directly to the original `Present`/`Present1` with the caller's sync
  interval and flags. A newly observed alias is logged once per thread with both pointers.
- The decision precedes `_lastPresentFlags`, borderless work, frame counting, the FG mutex and dispatch,
  synthesized-FG/NR work, V-Sync, Reflex notifications and the FPS limiter. A query's extra COM reference is released
  immediately through the hooked vtable, as in the source fix.

`tests/xefg-foreign-present` compiles the policy under ASan/UBSan and checks these source placements. Its wiring
checks were run before the hook change and failed there, then passed after it. No runtime qualification is claimed:
Lost Soul Aside needs a native Windows XeMFG run showing the alias line once and generated frames resuming, and a
swapchain-recreation case must show an old XeFG swapchain passing through without another dispatch or limiter sleep.
The reference's Metro 2033 Redux Linux result is historical evidence for the source fork, not this build.

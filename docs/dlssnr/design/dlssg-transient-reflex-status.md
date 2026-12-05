# DLSS-G through a passing Reflex mismatch (`[DLSSG] HideTransientReflexStatus`, 2026-12-05)

Status: implemented, host-tested (`tests/dlssg-transient-reflex`). Not yet observed in a game: the episode is rare.

## What happened

Witcher 3 (DX12, path tracing, DLSS RR, DLSS-G 3x with the Ada MFG unlock, Proton), session of 2026-12-05. On leaving
a menu the game toggled DLSS-G on, off and on within 200 ms. Streamline then logged, once:

```
dlfgPresent.cpp:141[updateStatus] eDLSSGStatusFailReflexNotDetectedAtRuntime - sl.reflex must be enabled and active 50470 != 50473
```

The Reflex marker frame ID was three frames behind the present's. From that moment the game only sent
`slDLSSGSetOptions(eOff)`; frame generation stayed off through later menus and through gameplay (the PT Optimization
mod's log: ~43 calls per second, all asking for off) until the setting was toggled by hand. Reflex itself was on
(`ReflexMode=2`), and the error appears in none of the three previous sessions. The player's report: frame generation
"sometimes turns off out of nowhere".

The game learns the status only through `slDLSSGGetState`: `DLSSGOptions::onErrorCallback` carries DXGI/Vulkan API
errors, not status. Retoque already hooks that call and passed the status through unchanged.

## What the option does

`retoque/hooks/Streamline_DlssgTransientStatus.h` holds the rule; `FilterTransientReflexStatus` in
`OptiScaler/hooks/Streamline_Hooks.cpp` applies it to every accepted `slDLSSGGetState`, after the game's struct holds
the status:

- Only `eFailReflexNotDetectedAtRuntime` (bit 1) is ever touched. Every other status bit reaches the game as is.
- An episode starts at the first report while the game's own request (`State::dlssgGameRequestsFg`, recorded before
  any OptiScaler policy) is DLSS-G on. With frame generation off the status changes nothing, so nothing is armed.
- Inside the episode the bit is hidden for at most 2000 ms from its first report. If the report clears, the episode
  ends; a later report opens a new one.
- A report that outlasts the window, or the option turned off mid-episode, is passed on from then until it clears:
  then Reflex really is missing and the game should react.
- The log has one line when an episode begins, one if it expires and one when it clears, with its length and the
  number of queries hidden.

On by default (`HideTransientReflexStatus=auto` is true). Turning it off restores the pass-through.

## What it does not show

The host suite proves the rule, the config round trip and the hook's placement. It does not show that Witcher 3
keeps frame generation on, nor that Streamline's own generation resumes once the IDs line up: the next episode in a
game will. Expected log: the "hidden from the game" line, then "cleared after N ms" with N well under 2000, and DLSS-G
interpolation still enabled. If it expires instead, the mismatch is not transient and this does not help.

Not investigated: why the frame IDs drift. Candidates are the game's own rapid toggle, the PT Optimization mod's
"No stutter when leaving a menu" switch (it keeps DLSS-G resources across menus) and the DLSS-G count override.

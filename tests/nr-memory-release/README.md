# nr-memory-release

Host checks for `[DlssNr] ReleaseWhenOff` (default off), the opt-in that frees NR's resident model and
textures while NR is switched off and video memory is tight
([design](../../docs/dlssnr/design/release-when-off.md); ported from shyvortex-presr commits `2708b9a6`,
`6ce814b5`, `b2d19482`, GPL-3.0 — the decision rule is theirs, the retire is this tree's existing
park/collector).

Two halves:

1. `cases.cpp` compiles the pure rule (`retoque/dlssnr/DlssNr_MemoryRelease.h`) under ASan/UBSan: the
   headroom reading (a zero budget is unknown, never "no room"), the decision table with its boundary
   values (strictly under 1 GiB frees, exactly 1 GiB does not; the out-of-VRAM window is inclusive at
   10 s), the per-owner tracker (off 3 s before any check, 1 s poll, any frame NR ran on restarts the
   timer — quick toggles never free, no owner never frees), and the out-of-VRAM note's sentinel and stale
   clock semantics. Ten planted mutants of the header must each fail.

2. Source guards: the four-point config round trip (`Config.h`, `Config.cpp` read + save,
   `OptiScaler.ini`, `Config.md`); the tick's order (key before the lock, `DlssNrEnabled` re-read under
   `g_nrMutex`, transition never stacked, `ParkUntrackedGeneration(false)`, no synchronous free or GPU
   wait, the collector stepped in normal order while the drain is outstanding); the five D3D12 NR-off call
   sites; the present fence proceeding only while a drain is pending; `eWarnOutOfVRAM` noted on the two
   results that can carry it, passed through unchanged; no menu control and no Vulkan wiring; project and
   docs entries.

No GPU, no Windows build, no game. An MSVC build, an in-game clear of `eWarnOutOfVRAM` after a release,
and Proton/native-Windows validation are pending (see the design note).

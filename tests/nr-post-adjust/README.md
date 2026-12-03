# nr-post-adjust

Host contracts for the post-NR picture adjustments (`[DlssNr] PostExposure..PostSaturation`,
`docs/dlssnr/design/post-adjust.md`). The adjustment kernel is janblade's OptiScaler-F5-DLSSNR-Multipass picture
adjustments (GPL-3.0), reduced to its kernel only: no LUT stack, no worker thread, no custom-LUT path.

## What it covers

- The pure math (`retoque/shaders/dlssnr/precompile/dlssnr_post_adjust_rule.h`), the same source the HLSL includes and
  the host compiles through `DlssNr::PostAdjust::Reference`:
  - neutral = identity, bit for bit, on both decodes (no decode/encode round trip);
  - `Clamp`/`IsNeutral`/`Requested` (NaN as 0, the 1e-4 neutral band, the -3..3 / -1..1 ranges);
  - exposure in EV, temperature keeping a grey's luminance, saturation keeping the OkLab hue angle (and -1 to grey);
  - the SDR white cap (brightening holds the peak channel at white, hue kept) and the linear-HDR highlight cap (a
    channel above paper white is not brightened);
  - the linear-HDR tone roll (curves ease into identity toward white, so a pixel just below white changes less than a
    mid tone one).
- Four rule mutants that break those guards (neutral identity, white cap, hue, tone roll) and must fail `cases.cpp`.
- Source guards on the wiring: the renderer parks the scratch while every control is neutral and dispatches only on
  `postAdjustWanted && wrote`, copies the graded scratch back over the output, retires the scratch on a changed
  contract; the pass itself refuses a neutral set; the shader object and scratch are retired on device migration; and
  every new file is in `OptiScaler.vcxproj` and `.filters`. Six source mutants must be rejected.
- Config round-trip of the eight keys is held by `tests/nr-invariants` (every `CustomOptional` `DlssNr*` member must be
  read, saved and shipped in `OptiScaler.ini`), and the `DlssNr_PostAdjust_Dx12::Constants` == `cbuffer Params` pair
  plus the committed bytecode header are checked there too.

## Not covered

No GPU, no shader compile (the DXIL is committed but not recompiled here), no game. MSVC build, native Windows and
Proton runs are pending.
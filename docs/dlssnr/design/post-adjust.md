# Post-NR picture adjustments

Status: implemented, opt-in, default off, host evidence only (2026-12-03).

A display colour grade applied to the composed output of the Neural Rendering pass, on D3D12, SDR and
linear HDR. It is janblade's OptiScaler-F5-DLSSNR-Multipass picture adjustments
(`OptiScaler/dlssnr/DlssNr_LutCustom.h`, GPL-3.0; commits `f55f63d9`, `8ec26641`, `ba4d1e97`,
`e742ff73` in range `7c6b6597..17366190`), reduced to its **adjustment kernel only**: the LUT stack, the
worker-thread lattice bake and the parallel custom-LUT path are not ported. Retoque has no LUT stack
(verified with rg), so the maths is evaluated analytically in one small compute pass instead of baked
into a lattice.

## 1. What it does

Eight controls, in the order they apply, each on light relative to the frame's white (1.0 = white):

1. **Exposure** (EV, -3..+3) — a gain on light; the only control that scales light above white.
2. **Brightness** (-1..+1) — up raises the black level per channel (a TV's brightness), down lowers it.
3. **Gamma** (-1..+1) — + brightens the midtones.
4. **Blacks** (-1..+1) — a bump on the dark tones, black kept.
5. **Whites** (-1..+1) — the same bump on the bright tones, white kept.
6. **Contrast** (-1..+1) — a curve around mid grey (0.18).
7. **Temperature** (-1..+1) — white-balance gains, normalised so a grey keeps its luminance.
8. **Saturation** (-1..+1) — chroma in OkLab, so the hue angle stays; a colour pushed outside the
   primaries is only taken as far as it stays inside them.

Exposure and temperature are gains on light; saturation is a chroma scale; the tone controls
(contrast, gamma, blacks, whites, brightness down) are curves on one tone value per pixel — the
pixel's luminance, sRGB-encoded — and the result is one ratio on all three channels, so hue and
saturation hold. The ratio is capped where brightening would take a channel past white (on linear HDR,
a channel already above paper white is not brightened at all), so nothing is clipped. Every tone curve
keeps 0 and 1, and a pixel whose luminance is at or above white is left alone; on linear HDR the curves
also ease into identity just below paper white (tone roll from 0.6 to white), so they meet the
untouched highlights with slope 1. Back to the output: linear HDR is the adjusted light, open-ended;
SDR scales light above white down by the peak channel (one scalar, so the hue holds) and sRGB-encodes.

## 2. Where it runs

The pass grades `target` — the composed output — **after** the output stabilizer (so the stabilizer's
held pixel is graded, not fought) and before the on-demand captures (so a capture shows the final
picture). It runs on every frame the resolve wrote, on every D3D12 route: after the upscaler, before
the upscaler, at present (SDR and, with `HdrPresent`, the decoded linear scRGB work texture) and on the
D3D11 bridge. Native Vulkan has no consumer of these keys and the menu never offers them there
(DEVELOPMENT.md rule 2).

The decode is Retoque's existing colour policy (`DlssNr_PresentColour.h`,
`hdr-present-conversion.md`), not a new classification:

- `isHdrBuffer` (linear HDR: `ColourIsLinearHdr` and a float-capable format) — the value is linear
  light; light relative to white is `value / WhitePoint` (the resolved paper white, which for an HDR
  present frame is the display's SDR white in scRGB units times the Paper white slider).
- otherwise (a tone-mapped or SDR frame) — the value is display-referred sRGB; light is
  `SrgbDecode(value)`, white is 1.0.

This is the same split the composition itself uses (`Passthrough`), so a frame the composition treats
as passthrough is graded as display sRGB and one it treats as linear HDR is graded as light.

## 3. Off path

Every control at 0 (its default) is no adjustment at all. The controls are clamped at every reader
(`DlssNr::PostAdjust::Clamp`), not only by the menu sliders, so a hand-edited ini cannot hand the
shader a value past its range or a NaN (NaN reads as 0). With every control neutral:

- no scratch is created and no pass object is built, and `Dispatch` records nothing — the resolve's
  output goes to the game unchanged, byte for byte (DEVELOPMENT.md rule 1);
- the pass's own `Dispatch` also refuses a neutral set, so a caller that skips the gate still records
  nothing.

## 4. Resources and lifetime

One stateless compute pass (`DlssNr_PostAdjust_Dx12`, 16 descriptor/constant slots, one dispatch a
frame) and one same-format scratch at the output's size. The shader reads the output (SRV) and writes
the graded result to the scratch (UAV) — a shader cannot read and write one resource in one dispatch —
and the scratch is copied back over the output with `CopyResource`. The scratch is parked (not freed)
when its size or format no longer matches the output, and both the pass object and the scratch are
retired with the device on migration and released at shutdown, exactly like the de-jitter pass. No
fence wait is added; the copy runs on the caller's own list.

## 5. Config and menu

`[DlssNr] PostExposure`, `PostBrightness`, `PostGamma`, `PostBlacks`, `PostWhites`, `PostContrast`,
`PostTemperature`, `PostSaturation` (floats, neutral defaults 0), full round-trip through `Config.h`,
`Config.cpp` read + save and the shipped `OptiScaler.ini` (held by `tests/nr-invariants`). The menu
card "Picture adjustments" is offered only when the D3D12 build carries the shader
(`DlssNr::PostAdjustAvailable()`) and only on a D3D12 route; native Vulkan shows nothing.

## 6. Evidence and limits

- `tests/nr-post-adjust` (host): the kernel as a pure C++ function over the same `_rule.h` source the
  HLSL includes — neutral identity bit for bit, exposure, temperature keeping a grey's luminance,
  saturation keeping the hue and the gamut search staying inside the primaries, the SDR white cap, the
  linear-HDR highlight cap and tone roll; plus four rule mutants and six source mutants that must fail.
- `tests/nr-invariants`: the eight config keys round-trip; the `DlssNr_PostAdjust_Dx12::Constants`
  struct matches the `Params` cbuffer; the committed bytecode header matches the `.cso`.

Not verified: MSVC build, GPU, games, Proton and native Windows. A successful host test is not a
correctness oracle for the D3D12 pass; the pass needs native Windows validation (DEVELOPMENT.md).

## 7. Naming and credit

The adjustment kernel is janblade's work (GPL-3.0, as above), reimplemented here with Retoque naming
(`Post*` keys, no LUT stack). No NVIDIA/Intel binaries, model weights or vendor bytecode are added; the
DXIL is compiled from the new HLSL with the native Linux dxc, and the source, bytecode and header stay
together (never format the generated header).
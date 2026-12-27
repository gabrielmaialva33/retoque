# Effect reading: can the edit be seen?

Status: implemented on D3D12, 2026-12-27; **not yet run in a game**. No setting. Native Vulkan has no pulse pass and
shows nothing.

## Why

"Running" and the log's "applied" say that the model's edit was composed. They say nothing of its size: a session in
which the edit was too weak to notice read as a success in both. The menu now says so.

## What it measures

The pulse metric's pass (`dlssnr_pulse.hlsl`, [pulse-metric.md](pulse-metric.md)) already reads the pass's output and
the game's frame under it over a 16x16 grid. Its fourth channel, until now zero, sums the luminance of
`|output - frame|` per pixel. `DlssNr_Effect.h` makes two numbers of it, averaged over 30 frames:

- **frame:** that sum over the frame's own light;
- **regions:** the mean of the same ratio in the 8 most changed tiles (3% of the picture). A tile darker than a tenth
  of the frame's mean is measured against that tenth, so rounding in a black corner is not an edit.

The scene may move: both pictures are the same frame. On a frame that is already tone mapped (SDR present) the values
are codes, and the shares are multiplied by 2.2 to stand for light.

**Faint** is frame under 1% *and* regions under 3%. 1% is about the smallest change of level an eye notices; the second
condition keeps an edit that is only a face from being called nothing.

| Six comparison captures, Witcher 3, 3440x1440, after RR | frame | regions |
|---|---|---|
| as captured | 7.7% to 17.3% | 26% to 48% |
| the same edits at a tenth of their strength | 0.8% to 1.7% | 2.7% to 4.8% |

One game and one model version. The limits are meant to miss a weak edit rather than to call a normal one weak.

## When it runs

Only while the NR panel is open: each frame it draws asks, and an ask lasts 500 ms. Then it costs one small dispatch
and a 4 KB copy a frame, and keeps the untouched copy that `original-in-target.md` otherwise skips; the pixels shown
are the same. Closed, the pass is parked and nothing is recorded. It is not measured with the edit hidden, a
comparison or a debug view on screen, or under the driver proxy.

## What is shown

- Faint: `Weak effect: only 0.4% of the picture's light changes.`, in amber, and what to try.
- Visible: the number, dimmed, with "Show all settings" on.
- Log: one INFO line when the verdict changes, `DLSS-NR effect: the edit moves ...`.

## What was checked

`tests/nr-effect` runs the rule on the CPU. `tests/nr-effect-d3d12` runs the production pass and bytecode on a GPU
(vkd3d-proton, RTX 4090, 2026-12-27): its sums matched the CPU's within 0.01% over eight pictures, among them edits
that cancel out and a change of colour alone.

## What it does not prove

- It measures where the pass writes. A frame the game discards or paints over afterwards still reads as visible.
- It is not quality: a bad edit is visible too.

## To check in a game

1. Panel open, normal settings: the number appears within a second and no warning.
2. Detail strength near 0: the warning appears; back at 1 it goes.
3. Panel closed: with GPU timing on, the cost returns to what it was.

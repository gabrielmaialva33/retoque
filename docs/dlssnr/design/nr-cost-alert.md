# "NR cannot keep up" notice

2026-12-03. The idea — show one dismissible notice when Neural Rendering's cost stays above the frame budget for a few
seconds — comes from DLSS5-NeuralScreen (PolyForm Strict: ideas only). No code, wording, tables or translations are
taken from that project; the trigger is built only on Retoque's own `GpuTiming` data.

## Contract

`retoque/dlssnr/DlssNr_CostAlert.h` holds the pure, host-tested trigger rule. The menu feeds it one observation per
frame (`CostAlertTick` in `DlssNr_Menu.cpp`, called from `menu_common.cpp` beside the advisor tick) and the NR panel
draws one amber notice with a **Dismiss** button when it is shown.

An observation is `nowMs` (monotonic clock), `costMs` (the confirmed GPU sample's `totalMs`, the whole NR dispatch
including model calls and composition), `frameBudgetMs` (`1000 / frame rate`: the base frame time while frame
generation is producing, else the presentation frame time), `fresh` (the sample is recent), and `generation` (the
sample's timing-contract generation, which changes when settings such as WorkingScale, Cadence or Passes change).

The rule, exactly as tested:

- `costMs > frameBudgetMs` accumulates a sustained window; the window is capped per tick (`kMaxTickMs` = 100 ms), so a
  long pause cannot read as "sustained".
- `costMs <= 0.9 * frameBudgetMs` resets the window (hysteresis); the band between 0.9 and 1.0 holds it.
- Unknown data never triggers and resets the window: a stale sample, a non-finite or non-positive cost, or a
  non-finite or zero budget.
- After `kSustainMs` (3 s) of sustained cost above budget, the notice shows once. It stays shown until dismissed; a
  dismissed notice stays dismissed for the session. A timing-contract generation change re-arms it.

## Eligibility (never a guess)

`CostAlertTick` only fills a real observation when all of these hold: Neural Rendering is enabled, the route has fence
timing (not native Vulkan, not the driver proxy), GPU timing is opt-in enabled, the sample is confirmed (`valid`), it
is fresh (`sampleAgeMs <= 1000`), and its `totalMs` is positive. Anything else is an unknown observation.

The cost is `totalMs`, not `modelMs`: it is the whole NR dispatch the user pays per evaluation. On a model-cadence
carried frame the dispatch is near zero by design, so a carried frame naturally falls below the budget and breaks the
sustained window; the notice therefore only fires when the pass keeps exceeding a frame even across the cadence
pattern. `totalMs` is one historical sample per accepted evaluation, not an average or the current frame's cost.

## Why the notice is not a control

The notice names the existing controls to lower — Working Scale, Cadence, Passes — but it changes nothing on its own
(DEVELOPMENT.md rule 2: a statement, never a control; there is no "lower it for me" button). The way out is the same
controls the panel already offers. Dismiss is the only action, and it does not write Config.

## Evidence and limits

Host tests only (`tests/nr-cost-alert`): the pure rule over synthetic observations, plus source guards for
stdlib-only, the notice wording, project registration and the shell/panel wiring. Not built with MSVC, not run on a
GPU or in a game: the trigger depends on `GpuTiming` producing confirmed, fresh samples, which no host suite exercises.
The frame budget is the observed frame time, not a target; when NR is already the bottleneck the frame time is
degraded, so the comparison is conservative rather than a precise "NR is X% of the frame" claim. With frame generation,
the base frame time is used when available, so interpolated presents do not over-report.

## Open questions

- Whether the observed (degraded) frame time, rather than a target budget, is the right denominator in practice; a
  target is deliberately not inferred because Retoque has no always-on NR frame target outside the advisor trial.
- Whether `totalMs` versus `modelMs` reads better in game: the choice is documented above and is a one-line change.
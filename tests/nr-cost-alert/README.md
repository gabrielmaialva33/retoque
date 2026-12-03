# nr-cost-alert

Host test for `retoque/dlssnr/DlssNr_CostAlert.h`: the pure "NR cannot keep up" trigger rule.

## What it proves

- Cost that stays above the frame budget for the full sustain window (3 s) triggers the notice, and not a moment
  sooner; each tick is credited at most one bounded interval, so a long pause cannot read as "sustained".
- Unknown data never triggers: a stale sample, a non-finite or non-positive cost, or a non-finite/zero budget resets
  the window.
- Hysteresis: cost in the band between 0.9 and 1.0 of the budget holds the window, cost clearly below resets it.
- Once per session: a dismissed notice stays dismissed while the settings are unchanged, and a timing-contract
  generation change re-arms it.

## What it does not prove

Nothing here runs `CostAlertTick`, `GpuTiming::GetSnapshot`, the renderer, or a real timing sample. It is a pure
decision-rule test, not a sensor/timing test; the notice's trigger depends on `GpuTiming` producing confirmed, fresh
samples, which this suite does not exercise.

## Run

```bash
python3 tests/nr-cost-alert/run.py
```
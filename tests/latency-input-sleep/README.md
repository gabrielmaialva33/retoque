# `latency-input-sleep`

`python3 tests/latency-input-sleep/run.py` compiles [`LatencyInputSleep.h`](../../retoque/misc/LatencyInputSleep.h) with
the production `set_marker` and `sleep` of the XeLL and LatencyFleX 2 outputs over fake sleeps, under ASan/UBSan.

- `SleepBeforeInput` off: the sleeps are the ones the outputs always had, at the simulation start.
- On: exactly one sleep per frame. It moves to the input sample only after three frames in order on one thread, and not
  while the frame before still simulates or waits on that thread to be presented.
- A game that starts or stops sleeping, frames without an input marker, and frames that never start.
- A render submit start moves after a sleep inside it only for the game with that quirk (Final Fantasy XVI).
- 23 mutants of the rule and of both outputs must fail; the key must be read, saved and documented.

It does not run XeLL, LatencyFleX 2 or a game, and measures no latency.

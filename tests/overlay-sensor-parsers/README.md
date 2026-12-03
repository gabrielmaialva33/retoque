# overlay-sensor-parsers

Host test for `retoque/menu/overlay_sensor_parsers.h`: the HWiNFO64 (`ParseHwInfo`) and MSI Afterburner
(`ParseAfterburner`) shared-memory parsers, driven over good, cut short and hostile blocks.

## What it proves

- Every element and string is read through `Parsers::View`, which bounds each read to the mapped bytes, so a
  header that claims more entries than the block holds, offsets far outside the view, or a view shorter than the
  header read nothing (or only what fits).
- Strings are matched only within their own fixed-size field: an unterminated label is not matched across its
  boundary, and hostile field contents do not read past the view.
- The parsers pick the named GPU's readings (not an iGPU's), the hot spot by name, watts rather than percents,
  and reject implausible temperatures, NaN and non-positive values.
- `FieldContains`/`FieldEquals`/`View::At` behave at their boundaries.

Unlike the Windows smoke test this was ported from, there are no guard pages; the parser's own `View` checks are
the boundary and AddressSanitizer catches anything that escapes a `std::vector`.

## What it does not prove

Nothing here runs `overlay_telemetry.cpp`, the worker thread, ADL/NVML/NVAPI/PDH/hwmon readers, or the overlay
rows. It is a parser contract test, not a sensor-reading test, and it says nothing about Windows or Proton runtime
behavior.

## Run

```bash
python3 tests/overlay-sensor-parsers/run.py
```
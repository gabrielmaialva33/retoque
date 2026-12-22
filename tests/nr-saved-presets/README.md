# `nr-saved-presets`

`python3 tests/nr-saved-presets/run.py` compiles the production
[`DlssNr_SavedPresets.cpp`](../../retoque/dlssnr/DlssNr_SavedPresets.cpp) with `Config.h`'s real option type, pass codec
and pass transactions, under ASan/UBSan, over a temporary folder.

- Every `[DlssNr]` key of `Config.cpp` is either in a preset or in this suite's list of keys that stay out, with the
  reason. **A new key fails here until it is put in one of them.**
- Names, listing, exact round trip, per-pass overrides, settings that stay out, values a game profile set for one run.
- Hand-edited files: missing, malformed or out-of-range values become the default; a file that is no preset changes
  nothing.
- Rename, delete, and a write that fails halfway keeping the old file.
- 11 mutants must fail. Source guards: deletion asks first, saving as new never replaces, messages are translated.

It draws no menu and runs no Windows file system.

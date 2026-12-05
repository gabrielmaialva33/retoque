# dlssg-transient-reflex

`[DLSSG] HideTransientReflexStatus` ([design note](../../docs/dlssnr/design/dlssg-transient-reflex-status.md)).

- `gate.cpp`: the rule in `retoque/hooks/Streamline_DlssgTransientStatus.h`, built with ASan/UBSan.
- `run.py`: the config round trip and the hook's placement read off the source, the rule, and seven mutants of the
  rule that `gate.cpp` must fail.

Host only. It does not show that Witcher 3 keeps frame generation on: that needs the game, and the episode is rare.

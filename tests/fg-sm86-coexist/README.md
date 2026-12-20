# sm86 coexistence

`python3 tests/fg-sm86-coexist/run.py` compiles production slices under ASan/UBSan. It runs
`Util::FindFilePath` with real temporary directories and a fake config/state, including the Unreal
root and extended Plugins searches. Private SR, RR and FG copies must not supply or shadow game
providers, including in the fixed `DLSS*` fallback. Direct files, lookalike names, custom provider
isolation and the local Streamline output exception keep their existing behavior. A mutant that
reopens the private subtree must compile and fail the intended check.

Host only: synthetic files, no Windows loader, mod, NGX, driver or GPU.

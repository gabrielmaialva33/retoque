# Ampere DLSS-G provider contract

`python3 tests/mfg-ampere/run.py` compiles the production planner and session policy with ASan/UBSan.
Synthetic providers exercise both frame counts, exact-build lookup, malformed images, non-local changes
in compressed PTX, stale memory, every write failing in turn, export-last ordering and successful commit.
It checks the adapter matrix, temporary restoration, admission order and terminal hold, plus source wiring.
The actual options replay and configuration round trip live in `mfg-provider-capacity` and `mfg-wrapper-preset`.
No Windows loader, real provider, driver, Streamline or game runs here.

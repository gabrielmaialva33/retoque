# LoadLibrary check skipping and Streamline's load

Run `python3 tests/library-check-skip/run.py`.

Compiles `State::GetOwner`, `DisableChecks`, `EnableChecks`, `SkipDllName` and `StreamlineProxy::LoadStreamline` as
written against fakes, under ThreadSanitizer (started through `setarch -R`).

- `owners`: an owner ends its own skip only, in any order and when it ends twice.
- `threads`: four threads start and end skips while a fifth asks. It sees `sl.` or nothing, never the empty name that
  means every library.
- `load`: three threads load Streamline. The interposer loads once, its checks are skipped while it does, and no
  caller returns before the exports are read.

Mutants drop the last owner instead of the one that ended, remove the lock on the owners, and remove the lock on the
load. A source guard keeps the three loader hooks asking `SkipDllName` once.

The race was found by reading the code, not in a game. No Windows loader lock is involved here: `LoadStreamline` must
not be called from `DllMain`.

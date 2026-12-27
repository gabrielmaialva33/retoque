# NR effect reading

```bash
python3 tests/nr-effect/run.py
```

Compiles `retoque/dlssnr/DlssNr_Effect.h` with g++ C++20, ASan/UBSan and `-Werror` and runs `cases.cpp`: the share of
light moved from a grid, codes against light, grids with nothing to read, faint against visible (nothing, half a
percent, a face, noise in the dark), the window, and when it is measured. Source guards: only the open panel asks, the
decision is made once a frame, and a frame is judged by the state it was recorded in.

The shader's numbers on a GPU are `tests/nr-effect-d3d12`. Not covered: whether the limits match what a person sees in a game.

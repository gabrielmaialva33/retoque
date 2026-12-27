# The effect reading on D3D12

Runs the production pass (`DlssNr_Pulse_Dx12`) and its committed bytecode on a real D3D12 device over known pictures,
and compares its readback with the same sums made on the CPU: an untouched frame, even edits, edits that cancel out,
one corner, a change of colour alone, and the slot ring. The verdict of `DlssNr_Effect.h` is checked for each. Shims
come from `tests/nr-hdr-d3d12/stubs`. No NGX, no OptiScaler DLL, no game.

Run only with no game mappings, under the shared lock:

```sh
flock -o "$XDG_RUNTIME_DIR/msvc-prefix.lock" python3 tests/nr-effect-d3d12/run.py
```

vkd3d-proton accepting the calls is not proof of native Windows validity, and nothing here says that the limits match
what a person sees in a game.

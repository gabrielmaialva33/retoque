# LSFG 4 offline prototype

Runs the 33 stages numbered 101..133 in Lossless Scaling 3.3's `lsfg-vk.dll` as one graph, on native Vulkan, with
the user's own copy of the DLL. It is a study tool: nothing here is used by Retoque, whose own D3D12 graph is
`retoque/lsfg/LsfgGraph4.h`, and no shader is written to disk.

```bash
./scenes.py make OUT                                # moving scenes and the true in-between frames
./run.py OUT/fast/in OUT/fast/v4 [--multiplier 3]   # LSFG 4
../harness/run.py --run-only --output OUT/fast/v31 OUT/fast/in   # LSFG 3.1
./scenes.py compare OUT/fast/true OUT/fast/v31 OUT/fast/v4       # true3 for --multiplier 3
./run.py --benchmark 1920x1080
```

The graph follows MAKO 5.9.0's `lsfg40.cpp` (GPL-3.0-or-later, Eugenio Segala and contributors). Which DLL shader has
which role is our inference from the shader interfaces. Two things are ours:

- **First stage.** The DLL has no counterpart to MAKO's 401, so the RGB pyramid is averaged 2x2 on the CPU. Stage 101,
  which continues the same pyramid, uses that filter. The benchmark does not include this stage.
- **Blend weights.** Stages 102 and 127 declare R16 outputs. Stage 103 puts those weights through `exp()`, and
  clamping them to 0..1 leaves ghosts and washed-out borders, so the declaration is changed to R16F in memory.

## First results, 2026-12-22

RTX 4090, 1280x720 synthetic scenes, PSNR in dB against the true midpoint, frames 6 and 7 of 8:

| Scene | LSFG 3.1 | LSFG 4 |
|---|---|---|
| `pan` | 40.64 / 40.28 | 38.73 / 38.34 |
| `occlusion` | 35.52 / 39.83 | 33.76 / 35.46 |
| `fast` | 36.39 / 34.40 | 38.22 / 36.69 |
| `hud` | 36.34 / 36.20 | 36.80 / 36.70 |

GPU time: LSFG 4 takes 1.78 ms per real frame plus 0.05 ms per generated frame at 1920x1080, and 2.00 + 0.11 ms at
3440x1440. The LSFG 3.1 harness takes 0.47 and 0.78 ms per x2 frame pair. The two come from different harnesses and
APIs, and this one puts a full barrier after every dispatch, so the LSFG 4 figure is not an optimized cost.

Not covered: game footage, HDR, a flow scale below 1, scene cuts, other GPUs. There is no reference output from Lossless
Scaling, so a remaining wiring error that only lowers quality would not be noticed.

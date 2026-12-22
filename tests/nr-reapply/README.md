# `nr-reapply`

Host contracts and mutants for DLSS-NR passes that repeat the last model pass's change instead of running the model
([design](../../docs/dlssnr/design/2026-12-22-reapply-pass.md)).

## What it verifies

1. `cases.cpp` compiles `DlssNr_Reapply.h`, `DlssNr_Chain.h`, `DlssNr_PassClamp.h`, `DlssNr_PassSettings.h` and the
   shader's own `dlssnr_reapply_rule.h` under ASan/UBSan:
   - the change is repeated in both directions, a zero gain is bit-exact, an encoded picture stays in `[0, 1]`, a
     passthrough float frame keeps its values outside it, and a non-finite answer becomes the model's input;
   - one dispatch at `r` times the gain equals `r` clamped steps;
   - the first pass never re-applies, and model settings a re-applying pass ignores do not make it a changed pass;
   - Dispatch's walk over all 2046 shapes of one to ten passes, clamp on and off: no dispatch or model call reads the
     texture it writes, one dispatch covers a run, model calls are counted apart, and the spare texture exists exactly
     when a dispatch writes it.
2. 13 rule mutants compile and must fail.
3. Source guards over the renderer: no instance is built for a re-applied pass and an existing one is given back,
   barriers are paired, no reset is left pending, GPU timing counts model calls, and the spare texture and the shader
   follow every lifetime path. Seven source mutants are rejected.

4. The same for both native Vulkan routes: where the repeat sits, that preparing it records nothing, its layouts and its
   lifetime. Five source mutants are rejected.

`vulkan.py` is run by hand: it compiles the production `DlssNr_Reapply_Vk` natively on Linux and runs it on every Vulkan
device of the machine under synchronization validation, against the same C++ rule. It needs a GPU, the Khronos validation
layer and `external/vulkan` (or `VULKAN_HEADERS`).

## What it does not verify

No GPU, D3D12 runtime or NGX. The renderer's own loop runs on a GPU in the offline replay
([dlssnr-loopback](../dlssnr-loopback/README.md)); the design note records those runs.

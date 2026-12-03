# NR lean barriers

Run `python3 tests/nr-lean-barriers/run.py`. Host: compiles the verbatim D3D12 `BarrierBatch` header
and the verbatim Vulkan `Transition`/`TransitionBatch` bodies (extracted from the live sources) against
minimal stubs with ASan/UBSan, then checks what each arm records:

1. `LeanBarriers` off is byte-identical to the legacy path: every D3D12 transition emits its own
   `ResourceBarrier(1, ...)` equal to the extracted `Barrier()` from `DlssNr_Dx12_Resources.cpp`, and
   the Vulkan batch calls the extracted `Transition()` per item.
2. `LeanBarriers` on merges only adjacent transitions: the flattened barrier list and its order equal
   the legacy list, grouped at the explicit Flush boundaries, with no-op transitions (same state) and
   null-handle images skipped in every arm.
3. Capacity flush: 17 gathered transitions go out as two calls (16 + 1), and the destructor flushes
   what was gathered.
4. Source guards: the `DlssNrLeanBarriers` default stays `false`, and the lean-off / merged-flush
   emission sites are still present in the sources.

The stubs (`d3d12.h`, `vulkan_stub.h`) are recording fixtures, not API simulations: the real Windows
and Vulkan interfaces are compiled by the Release build, and GPU behavior still requires native
Windows validation. The suite documents the equivalence argument of
`docs/dlssnr/design/lean-barriers.md`; it does not measure performance.

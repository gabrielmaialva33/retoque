# NGX CreateFeature output handle

Run `python3 tests/ngx-create-handle/run.py`. To reproduce the regression on the
original source, run `python3 tests/ngx-create-handle/run.py --revision 883633be`.

The runner compiles the unmodified handle-assignment slices from D3D12
`TryCreateOptiFeature` and Vulkan `NVSDK_NGX_VULKAN_CreateFeature1` with the SDK's
actual handle declaration, g++ C++20, ASan/UBSan and `-Werror`. The anchors include
the entire assignment and its conditional (if any), not a copied implementation.
Both APIs share this assignment for SuperSampling and RayReconstruction.

Each slice receives three output slots: null, a garbage pointer (`0x7FA`), and a
still-live handle returned by an earlier creation. The second creation must
return a distinct allocation with its new ID and leave the previous ID intact.
The fixture frees the old allocation and confirms the new one remains readable.
Before the fix, both garbage cases fail under UBSan and both old-handle cases
fail the identity assertion; null succeeds. After the fix all six cases pass.

This is a CPU assignment contract. It does not execute the complete NGX entrypoint,
ReleaseFeature, provider selection, failure cleanup, GPU work or a game. Fixture
`delete` calls clean up the test's allocations; they do not model production
ReleaseFeature ownership. Existing production handle retention is unchanged.

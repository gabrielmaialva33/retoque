# DLSS create overrides and the game's parameter block

Run `python3 tests/ngx-create-params/run.py`.

Compiles `retoque/proxies/NgxCreateParamsRestore.h` with the overrides cut out of `DLSSFeature::ProcessInitParams` and
`DLSSDFeature::ProcessInitParams` against a fake parameter block with the SDK's own interface. The create must see
`FreeMemOnReleaseFeature=1` and no allocator callbacks; afterwards the block holds the game's values again, over
repeated creates, successful or not. A source guard checks that all six create paths (D3D11, D3D12 and Vulkan, for both
features) take the values directly before the overrides.

That NGX reads the five values only during the create is not proven here. It was measured on the real libraries:
[record](../../docs/linux-proton/fork-fixes-20261222.md#when-ngx-reads-the-values).

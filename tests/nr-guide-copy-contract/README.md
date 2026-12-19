# D3D12 guide copy and first-device contract

`python3 tests/nr-guide-copy-contract/run.py` compiles production `TypedGuideFormat`,
`CreateGuideClone`, copy-compatibility helpers and `ReadableGuide` with host D3D12 fakes,
ASan and UBSan. The fake independently classifies DXGI families and observes actual
creation attempts, copies, barriers and parked resources. It rejects cross-family and
cross-device copies. This suite also runs `owner-run.py`.

The guide scenarios cover changed extents/mips/arrays/MSAA count and quality, changed
format family or device, legal alternative reuse, illegal packed-depth-to-R32 fallback,
failed FORMAT_INFO queries and mismatched plane counts. Matching two-plane copies and
matching MSAA descriptors remain accepted; unavailable evidence refuses recording.

`owner-run.py` extracts the production retained owner, `EnsureCompose`, the real Dispatch
prefix before tracking/timing/barriers, and the CaptureGuides prefix before ring effects.
It verifies first-device AddRef/repeat/no-extra-AddRef, explicit second-device refusal
without replacing the old pass, pass/list/resource/exposure consistency, and capture
mip-zero plane availability and single-sample quality. The owner is retained for the
process session. Changing device requires restarting the process: partial Shutdown does
not authorize hot rebinding of residual capability and renderer caches.

The owner fixture includes the real portable advisor runtime, left off. It holds
the advisor mutex while running each case (a 15-second case timeout detects an
unexpected acquisition), checks an empty decision on admitted Dispatch prefixes,
and verifies that counters/clock state stay idle. Both capture-prefix fixtures
compile the production depth-observer scope with only its activation gate faked
off. They do not execute observer hooks or the post-commit `Captured` notification.

Present capture intentionally copies mip zero of depth plane zero, not stencil. A donor
may have extra mips or a stencil plane; numeric source indices of other planes are not
used as destination indices. Full-resource typeless guide copies require identical whole
shape, sample count/quality, DXGI family, plane count and device.

These are host contracts, not proof of GPU completion, NGX format acceptance, visual
quality, Windows hardware behavior or latency. Native Windows/RTX3060 qualification
remains pending. `nr-before-upscale` separately tests actual entrypoint refusals before
state normalization and scratch allocation, while retaining its strict state-restoration
simulation and existing small format vocabulary.

2026-10-30 ([dx12-robustness.md](../../docs/dlssnr/design/dx12-robustness.md)): the fake devices carry an adapter LUID
and may wrap one another; a wrapper's resources report the device beneath, and a copy is cross-device unless both
sides resolve to one device. `wrapped-device` makes and reuses a guide clone through a wrapper's list and refuses a
guide from another adapter. `owner-run.py` adds `dispatch-wrapped` (a pass on the wrapper accepts the game's resources
on the device beneath), `dispatch-wrapped-foreign` (not from another adapter) and `dispatch-wrapped-list` (a pass on
the real device still refuses the wrapper's list: lists are held to the exact device).

The 2026-11-26 b1 case also executes the production capture replacement/retention fragment: source references
are acquired only after capacity and both tracking admissions succeed, and parking uses the capture write Usage.
Capacity/Track refusal acquires no source reference. This is host ownership evidence, not a GPU lifetime run.

The growth case joins the production capture selection, allocation and commit slices (omitting GPU
recording). It exercises the adapter/sample cache, reuses without queries, unknown and low budgets,
allocation and tracking rollback, and a tail blocked by writes, unsettled reads and retirement capacity.
Sizes, adapter, submission predicates and parking are fakes, not evidence of DXGI residency or fence timing.

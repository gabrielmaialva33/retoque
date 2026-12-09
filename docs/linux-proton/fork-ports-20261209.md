# Five always-on crash/stability fork ports (2026-12-09)

Five GPL-3.0 community fixes were reviewed against the 2026-12-09 upstream merge and adapted separately. No config
key, NR shader/model, frame-generation protection or default-setting changed. Host tests and a Release build passed;
no game, GPU, Wine/Proton or native-Windows runtime qualification was run, and nothing was deployed.

## NGX `Shutdown1`: one driver-core output-word helper

Sources: ShyVortex/OptiScaler-NR-PreSR-MFG `e7c429b7`, from wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass `7cd3e6c4`.

The current tree already had the important ABI boundary: public one-argument adapters call distinct two-argument
driver-core slots. The port keeps that boundary and routes all three adapters and both custom raw-runtime fallbacks
through `NgxDriverShutdown::Call` in `retoque/proxies/NgxDriverShutdown.h`, which zeroes and supplies the
remaining-instance word. Direct edits to the three public NGX input files were therefore unnecessary.
Replacement-feature and independent NR runtime ABIs are unchanged.

`tests/nr-shutdown` exercises every adapter with a fake core that requires and writes the second argument. Source and
compile mutants reject bypassing the helper or dropping the argument; `upstream-review/custom_abi.py` covers the same
custom-runtime call.

## D3D11 bridge: do not wrap `Dx11wDx12SC` twice

Source: wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass `01a92090`.

`D3D11CreateDeviceAndSwapChain` now recognizes both factory-owned types, `WrappedIDXGISwapChain4` and `Dx11wDx12SC`,
releases whichever QueryInterface reference it obtained and skips the second wrapper. Raw swapchains retain the old
wrapping path. The new production-slice case in `upstream-review/d3d11_wrap_guard.py` failed before the change on the
bridge case and now passes raw, wrapped, bridge and failed-creation cases; removing the bridge query is a rejected
mutant.

## DX overlay: serialize without holding the menu lock across FG deactivation

Source: wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass `36ff8216`.

This is a reconciliation with the upstream merge, not another lock domain. The merge had already added blocking
`_menuMutex` acquisition around Present and cleanup, outside `g_dx12OverlayMutex`. Cleanup now deactivates FG first,
then takes `_menuMutex` immediately before the inner overlay mutex. FG deactivation may wait for its present thread,
which also enters this overlay; holding the menu mutex there recreates the deadlock risk.

Present uses `try_to_lock` on the same recursive mutex and returns before device or ImGui work when another thread
holds it, so the caller forwards that present without rendering. Same-thread re-entry remains recursive. Theme
application shares the same outer lock. `tests/menu-status-owner` checks the ordering and rejects both the blocking-
Present and lock-across-deactivation mutants; `tests/bridge-lifetime` retains the production render-target and FG
lifetime cases.

## Hosted Streamline: one init/shutdown transaction and owned failure cleanup

Sources: A7mdwassa/OptiScaler-NR-PreSR-MFG `e55bf9b7` (ShyVortex PR #55) and
ShyVortex/OptiScaler-NR-PreSR-MFG `7bc8f89a`.

A recursive `_initMutex` serializes `InitWithD3D12`, `InitWithD3D11` and `ShutdownD3D12`. It is acquired before
Streamline loading; current callers are device/swapchain paths, not DllMain or another loader-lock callback. The
nonblocking interposer swap is untouched. Ownership/readiness predicates live in
`retoque/proxies/StreamlineSessionPolicy.h`.

A successful hosted D3D12 `slInit` marks the session as owned inside `InitStreamline`, before the current tree's
additional support checks. Failure after that point releases the owned session through `ShutdownD3D12`; a failed
`slInit` owns nothing and calls no shutdown. Both DLSS-G swapchain creators and `EvaluateState` require readiness,
not merely a loaded DLL. The existing `_swapChain` guard and nonfatal bundled-binding fallback remain. Vulkan keeps
its separate raw shutdown path.

`tests/fork-compat` runs 35 production binding/init cases, including a forced two-caller init interleaving, owned and
idempotent shutdown, failed-device/Reflex release and a clean retry. All ten mutants are rejected, including
unserialized init and retaining a half-created session. `sl-interposer-unhook` and `sl-disable-ota` also pass.

## Vulkan overlay: one live owner across DXVK and vkd3d-proton

Source: ShyVortex/OptiScaler-NR-PreSR-MFG `77c556b9` (PR #52).

Only the owner/stale policy was taken. The existing `_ImVulkan_Info.Device` identifies the owner and `_scExtent`
supplies its area. A smaller foreign-device swapchain returns before the existing drain while the owner has presented
within the last second; equal/larger candidates may take over, and a smaller one may take over once the owner is
stale. Owner creation and presents refresh the lease.

Retoque's `_vkPresentMutex` -> `_vkCleanMutex` order, drain/abandon behavior and per-thread `ScopedSkipVulkanHooks`
are unchanged. The source's lock replacement and State guard change were deliberately not taken.

`tests/vulkan-menu-lifecycle` compiles the whole production overlay and covers the policy truth table, fresh-small
rejection with no teardown or present modification, larger takeover and stale-small takeover. An always-takeover
mutant must fail. Existing concurrency, failed-drain, window-handoff and device-loss cases still pass.

## Verification and remaining qualification

- Initial port validation with `python3 tests/run_all.py --tier host --jobs 4 --strict` under the requested systemd
  memory limits: **172 PASS, 0 FAIL, 0 SKIP**.
- After moving both helper headers under `retoque/proxies/`: `python3 tests/nr-shutdown/run.py`,
  `python3 tests/fork-compat/run.py --mutations` and `python3 tests/upstream-review/run.py` all PASS.
- `python3 tools/check_docs.py --write-catalog && python3 tools/check_docs.py`: PASS (444 Markdown files/catalog).
- clang-format 22 on changed lines: no new whole-file warnings relative to the merge base; new headers are clean.
- `./build-local.sh Release` after the helper move: PASS. `x64/Release/OptiScaler.dll` SHA-256
  `c174bdadb5d3ecae445aa1e58d77449068fdc7668cc3bae3c6f6c9daae4d56d4`. LINK also emitted LNK4098 (`LIBCMT`
  conflict); the DLL, forwarder and window host were produced.

Still required before runtime qualification: clean NGX shutdown on Windows and Proton, a D3D11 bridge title that
previously double-wrapped, FG Present/cleanup contention, concurrent and failed hosted-Streamline startup, and a
DXVK + vkd3d-proton two-device overlay run checking menu behavior and device loss/Xid. Native Windows D3D12
validation remains separate from Proton acceptance. These host fixtures do not establish GPU behavior, image quality,
performance or real plugin/driver compatibility.

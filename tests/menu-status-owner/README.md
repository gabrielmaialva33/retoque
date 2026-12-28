# Menu owner, NR Status and the FG tab's OFF line

Run `python3 tests/menu-status-owner/run.py`.

Compiles the production pure owner/status headers and the extracted production `OptiInputWndProc` against
minimal Win32 fakes, the production `MenuOnOtherWindow` with fake windows, plus the actual Status collector/drawer with Config/NR/ImGui fakes, with g++ C++20, ASan/UBSan and warnings as errors. Covers alternating windows,
a destroyed owner, the 1 s timeout, non-refreshing secondary presents, a parent and its child, the frame generation
window beside and inside another one, an FG swapchain without a known window (one mutant per rule), last-message forwarding without the input mutex, lost-chain erasure, unknown and reused HWNDs.

The Status matrix covers off with stale model/failure data, failure, waiting, D3D12/native Vulkan,
hidden edit, requested pass/cadence wording, resolved regular/RR scales and model basename privacy.
The collector fixture verifies the NR-off early return, table-not-visible early return, source values,
driver refusal, D3D11 no-pass hook suppression and native scene override. Source guards keep ownership before
device queries under the overlay mutex and require `_menuMutex` outside `g_dx12OverlayMutex` in both Present and
Cleanup. Present uses `try_to_lock` and returns before ImGui/device work when another thread holds the mutex;
Cleanup acquires it only after `fg->Deactivate()`, which may wait for a presenting thread. Theme application uses
the same outer lock. Mutants restore each deadlock shape and must fail. The upstream foreign-chain refusal, Status
diagnostic bindings, rejection of costly/mutating calls and read-only card registration are retained.

`fg_off_reason.cpp` runs `retoque/menu/FgOffReason.h`, the sentence under "Status: OFF" in the Frame Gen tab: which
reason comes first (no swapchain, no upscaler, the switch, the game, waiting), and the hint for an input without an
output or the reverse. One mutant per rule; source guards hold the facts `RenderFGStatus` hands to it.

No MSVC/DLL, Win32, ImGui, Vulkan, GPU or game execution. Fakes do not qualify OS subclass ordering or layout.

# DLSS 5 Neural Rendering (`retoque/dlssnr`)

A self-contained module that drives NVIDIA's DLSS Neural Rendering model (`nvngx_dlssnr.dll`, NGX
feature 18) over the frames OptiScaler already handles. Nothing in it is officially supported by
NVIDIA; the model ships in driver packages and is not redistributed here.

Native Vulkan sequential passes: [design and first safe slice](../../docs/dlssnr/design/nr-vk-passes.md).
`DlssNr_VkChain.h` implements portable decisions only; it is not connected to the renderer. Vulkan
continues to use one/master until the submission/completion and live heap-budget adapters exist.

## For maintainers: how to remove it

There is no compile switch. There used to be one, `OPTI_DLSSNR`, and it was removed on purpose: once
the composition became an ordinary shader class beside the others, code behind an `#if` was code
nobody compiled and therefore nobody tested, and thirty-two guard lines across nine files made every
future refactor riskier for whoever maintains this next. The call sites are now what they always
claimed to be — one line each — so deleting them is the removal.

**The procedure, in full:**

1. Delete `retoque/dlssnr/` and `retoque/shaders/dlssnr/`.
2. Drop `dlssnr_forwarder.vcxproj` from the solution.
3. Delete the call sites below, and the `[DlssNr]` block in `Config.h` / `Config.cpp`.

Nothing else refers to it. The list grew with the present-time host, the exposure scan and the
Vulkan route; it was six files once, and a grep for `DlssNr` outside the two module directories is
what keeps it honest (last taken 2026-09-23).

| File | What the calls do |
|---|---|
| `inputs/NVNGX_DLSS_Dx12.cpp` | the pass after an upscale on each evaluate route, the pre-upscale scope, the exposure scan's feature-release boundary (`docs/dlssnr/design/exposure-scan-capacity.md`) |
| `inputs/NVNGX_DLSS_Vk.cpp` | the Vulkan pass after an upscale |
| `inputs/NVNGX_DLSS_Dx11.cpp` | `dlss_12` as the D3D11 DLSS default while NR is on and `Dx11Upscaler` is unset (`Dx11DefaultUpscaler`), and the note at each evaluate (`NoteDx11Evaluate`, with the evaluate's context, parameters and result): native D3D11 DLSS reported where it leaves the pass inert, and at HookMethod 2 its depth and motion handed to the native guide transport for the bridge's present host |
| `upscalers/IFeature_Dx11wDx12.cpp` | the pass and pre-upscale scope inside the D3D11-on-D3D12 bridge, the D3D11 probe |
| `upscalers/IFeature_VkwDx12.cpp` | the pass and pre-upscale scope inside the Vulkan-on-D3D12 bridge |
| `wrapped/wrapped_swapchain.cpp` | the present-time pass (`RunPresentPass`), and each swapchain's colour space for its HDR decision (`DlssNr::SwapchainColour`: creation, `SetColorSpace1`, ForceHDR's own two, resizes) |
| `hooks/FG_Hooks.cpp` | the present-time pass from OptiScaler's frame-generation present |
| `with_dx12/dx11_with_dx12_sc.{h,cpp}` | the D3D11 bridge's present host (`PresentHost`), and the colour space it is told on `SetColorSpace1`, in both of its branches |
| `hooks/D3D12_Hooks.cpp` | exposure-scan resource notes (a placed resource's with its heap) |
| `resource_tracking/ResTrack_dx12.cpp` | exposure-scan resource notes and submission tracking |
| `nvapi/NvApiHooks.cpp` | CUDA kernel wrapper hook for `[DlssNr] KernelProfile` (`DlssNr::KernelProfile::WrapNvapi`); with NR on, the driver's NR overrides read through `NvAPI_DRS_GetSetting` (`DlssNr::DrsOverride`) |
| `hooks/Vulkan_Hooks.cpp` | the device extensions the Vulkan route needs (`VkExt`); with NR on, the driver-init gate around the vkCreateDevice call down (`DriverInitGate`) |
| `hooks/Streamline_Hooks.cpp` | the Streamline boundary probe (`DlssNr::SlBoundaryProbe`: installed with `sl.interposer.dll`, removed with it), and every Streamline log message handed to the Vulkan present host's pacer trace (`DlssNr::VkPresentHost::NoteStreamline`, in both SDK generations' callbacks; it returns at once unless `[DlssNr] VulkanPresentTrace` is on); and the game's own DLSS-G request, before any OptiScaler policy, into `State::dlssgGameRequestsFg` for `PauseWithoutFrameGen` (`docs/dlssnr/design/pause-without-frame-gen.md`); and the game's own Streamline NR (`DlssNr::SlNativeNr`: slInit's load request, slEvaluateFeature's answer for feature 1004, the uplift tags; atomics only, `docs/dlssnr/design/streamline-native-nr.md`) |
| `dllmain.cpp` | the session guard's start and orderly end, game profiles and the driver gate at load, and on an unload the crash note's filter given back (`DlssNr::CrashNote::Uninstall`) |
| `menu/menu_common.cpp` | the Neural Rendering tab and its card (`DlssNr::RenderMenu`), the timing row, the toggle key, compare tags, the scan meter |
| `Config.h` / `Config.cpp` | the `[DlssNr]` declarations and their read/write runs |

`shaders/output_scaling/OS_Dx12.h` also takes a downscaler argument NR passes; it defaults, so it
needs no edit.

The config block is contiguous and marked `removable as one block` at both ends, so it lifts out
whole rather than needing to be picked apart.

One change outside the module is **a genuine upstream fix, separable on its own and worth taking
regardless of this feature**: `shaders/output_scaling/OS_Dx12.cpp` sized its dispatch from the global
current feature rather than from the resources passed in. Those coincide for the conventional Output
Scaling chain, so the bug stayed invisible until something else called it.

## Files

The pass itself lives under `shaders/dlssnr/`, dispatched like every other shader here. What stays in
`dlssnr/` is the parts that are not the shader: the menu, the capture, the forwarder, the proxy
experiment.

| File | Role |
|---|---|
| `DlssNr_PresentDepth.h`, `DlssNr_PresentDepthTables.h`, `DlssNr_PresentDepthDx12.h/.cpp` | Startup-only D3D12 `PresentDepth=log`: bounded CPU observation, independent ranks/refusals and separate clock; never supplies a guide to NR. [Design](../../docs/dlssnr/design/present-depth-without-upscaler.md), [host suite](../../tests/nr-present-depth/README.md); game/native qualification pending |
| `DlssNr_MaskInspection.h` | `MaskInspection=log`, slice 0 of character inspection: a fixed-size value snapshot of what one D3D12 present Dispatch gave the model and its resolve, said in the log on change (two-second gap, 256 lines); reads no pixel, keeps no resource, off by default and inert. [Design](../../docs/dlssnr/design/character-inspector.md), [host suite](../../tests/nr-mask-inspection/README.md); not run in a game |
| `DlssNr.h` | umbrella header; documents the call sites |
| `DlssNrFeature_Dx12.h` | the namespace-level API the menu and the call sites use |
| `DlssNr_Menu.cpp` | the settings panel |
| `DlssNr_Advisor.h`, `DlssNr_AdvisorRuntime.h`, `DlssNr_AdvisorPolicy.h`, `DlssNr_AdvisorMenu.h` | Pure cost-trial policy and temporary Dispatch overrides, fed by confirmed GPU timing; [design](../../docs/dlssnr/design/nr-advisor.md), [host contracts](../../tests/nr-advisor/README.md). No image-quality judgment or game qualification. |
| `DlssNr_Capture.h` | the raw burst: eight consecutive before/after frames as raw bytes, for temporal work |
| `DlssNr_Readback.h` | the texture-to-readback copies both captures use: typed footprint, readback heap, states |
| `DlssNr_PairCapture.h/.cpp`, `DlssNr_PairCaptureDx12.h` | the comparison capture: one frame as read and as written, copied on the pass's list, read back once the GPU is proven past the copies, written by a thread of its own into `retoque-captures/` with a provenance record; the pure half (state machine, names, cap, record, the menu button) is the header; `../../docs/dlssnr/design/comparison-capture.md`, tested by `tests/nr-capture` |
| `DlssNr_PairCaptureVk.h/.cpp`, `DlssNr_VkPairCapture.h`, `DlssNr_PairCaptureWriter.h` | native Vulkan after-upscale pair capture: sampled float32 snapshots, serial recording retirement plus executed marker, bounded ownership under the route mutex, and the shared PNG/PFM writer; [design](../../docs/dlssnr/design/nr-vk-pair-capture.md), [host tests](../../tests/nr-vk-pair-capture/README.md); GPU qualification pending |
| `DlssNr_ImageFile.h` | the capture's PNG (stored deflate, tEXt) and PFM writers and the row conversions; no WIC, no zlib |
| `DlssNr_SessionGuard.h`, `DlssNr_Session.h/.cpp`, `DlssNr_ProcessEnd.h/.cpp` | the session guard (`[DlssNr] SessionGuard`, off by default): a marker beside the DLL while NR runs, the process's own end seen by a hook on `ntdll!NtTerminateProcess` (a normal quit clears it; an exception, an exit code or a device NR saw lost is recorded), and on the next launch NR kept off with a notice and "Enable anyway". The decisions and texts are the header; `../../docs/dlssnr/design/session-guard.md`, tested by `tests/nr-session-guard` and, for the hook under Wine, `tests/nr-session-exit` |
| `DlssNr_DriverInitGate.h` | the driver-init gate: a vkCreateDevice (NR on) and the model's NGX initialisation or feature creation never at once, on every route; innermost in the lock order, bounded, re-entrant; `../../docs/dlssnr/design/nr-vulkan-present-host.md`, "The driver-init gate (2026-10-30)", tested by `tests/nr-driver-init-gate` |
| `DlssNr_WorkingScale.h/.cpp` | what `WorkingScale=auto` resolves to on the GPU the pass runs on; `../../docs/dlssnr/design/working-scale-auto.md` |
| `DlssNr_Proxy.h/.cpp` | the experiment in reaching the model through the driver core instead of the forwarder; see `../../docs/history/FORWARDER_INVESTIGATION.md` |
| `forwarder/` | the caller-gate shim, built by `dlssnr_forwarder.vcxproj` into the release layout |
| `DlssNr_DirectRuntime.h/.cpp` | `ModelLoader=direct`: the forwarder's D3D12 calls made from OptiScaler.dll, passing the caller check through the model's own `GetModuleFileNameW/A` imports (wilsjo2's technique); `../../docs/history/FORWARDER_INVESTIGATION.md` |
| `DlssNr_ModelFile.h/.cpp`, `DlssNr_ModelFileFind.h` | `[DlssNr] ModelFile`: the start-up configuration, named-file resolution, labels and loaded-module lookup; `auto` keeps the legacy search at each loader, and UseProxy stays separate (refused while a file is named); `../../docs/dlssnr/design/model-file.md`, tested by `tests/nr-model-file` |
| `DlssNr_DiagnosticReport.h` | the panel's "Copy NR diagnostics" text: `Inputs` (values the menu already reads, fetched on the click), `Build` (Build, Detected, Used, Settings, GPU timing and LSFG sections; NR off is the build and one line), `StripFrameFields` (the timing contract's settings only) and `Redact` (absolute paths to `<path>`); standard library only; `../../docs/dlssnr/design/diagnostic-export.md`, tested by `tests/nr-diagnostic-report` |
| `DlssNr_Funnel.h` | the engagement funnel: per route, evaluates eligible with NR on, ran, and each named decline, balancing to zero; lock-free, constant-initialised, read by the diagnostic export and the crash note; only the D3D12 after-upscale route is counted so far; `../../docs/dlssnr/design/engagement-funnel.md`, tested by `tests/nr-funnel` |
| `DlssNr_CrashNote.h/.cpp` | the last-chance crash note: an unhandled-exception filter installed at the first evaluate with NR on, chained to the one it replaced, writing three lines (code, module+offset by export name, last NR stage, funnel) to OptiScaler's log through a handle opened at install, without allocating; the formatting is the header; given back on an unload by `dllmain.cpp`; `../../docs/dlssnr/design/engagement-funnel.md`, tested by `tests/nr-crash-note` |
| `DlssNr_ModelStats.h` | the text about the model's own VRAM count (`dlssnr_query_stats` / `DirectRuntime::QueryStats`, asked by `ReportModelVram` after each D3D12 build): the INFO line, the DEBUG line without a figure, MiB rounding; standard library only; `../../docs/dlssnr/design/model-vram-stats.md`, tested by `tests/nr-model-stats` |
| `DlssNr_NgxInfo.h/.cpp` | the `DLSS-NR NGX:` line at the first build (loader, its build, whether it routes feature 18 itself, the model) and the 616.64 pairing check; `Described`, a lookup-only read of it for the diagnostic export; `../../docs/dlssnr/design/ngx-driver-616.md` |
| `DlssNr_DriverGate.h` | NR's minimum NVIDIA driver: below 610.88 on native Windows NR is off for the session (volatile; applied by `ApplyDriverGate` in `DlssNr_Session.cpp`), and after any NGX `FAIL_OutOfDate` no loader creates the model; header-only, tested by `tests/nr-driver-gate`; `../../docs/dlssnr/design/driver-gate.md` |
| `DlssNr_PeScan.h` | header-only byte scans both of those act on: the model's caller-path import slots, the loader's feature-18 table; tested by `tests/nr-model-loader` |
| `DlssNr_Dx11Guides.h`, `DlssNr_Dx11Guides.cpp` | a native D3D11 DLSS evaluate's depth and motion carried to the present pass on the D3D11 bridge (`HookMethod=2`): upstream's shared-texture transport (a depth-stencil through a shader-resource-only copy of its own), a list of its own that copies them into the present guide ring through the same capture core as a D3D12 evaluate, the identity rules deciding at the present. The decisions are pure (`Dx11Guides`); `../../docs/dlssnr/design/dx11-native-dlss-guides.md`, step 3, tested by `tests/nr-dx11-native-guides` and, on real devices under Proton, `tests/dx11-guides-transport` |
| `DlssNr_DrsOverride.h` | the driver's NR settings (R610+ ids, not in the vendored nvapi) as `NvAPI_DRS_GetSetting` returns them, with NR on: each value logged once and on change, the NR preset selection reported to its reader as off (`[DlssNr] Preset` selects the model), the two enable switches reported only; with NR off never reached; `../../docs/dlssnr/design/model-310-9-16.md`, tested by `tests/nr-drs-override` |
| `DlssNr_Dx11Route.h`, `DlssNr_Dx11Upscaler.h` | a D3D11 game's DLSS with NR on: `dlss_12` (the bridge, which runs the pass) chosen over native D3D11 DLSS when `Dx11Upscaler` is unset, and native D3D11 DLSS, where the pass cannot run, said once in the log and shown in the panel. The decisions are pure (`Dx11Route`); `Dx11Upscaler` is the header-only layer the call sites and the panel use; `../../docs/dlssnr/design/dx11-native-dlss-guides.md`, tested by `tests/nr-dx11-route` |
| `DlssNr_PresentColour.h` | what the present hosts do with a presented frame: with `[DlssNr] HdrPresent` off, HDR10/PQ, scRGB and other non-sRGB swapchains are declined, as they always were; with it on, HDR10 and scRGB are converted and the rest declined, each with its reason (`ResolvePresentColour`); `../../docs/dlssnr/design/nr-present-hook.md`, `../../docs/dlssnr/design/hdr-present-conversion.md` |
| `DlssNr_VkPreUpscale.h`, `DlssNr_VkPreObserve.h`, `DlssNr_VkPreRuntime.h/.cpp`, `DlssNr_VkPreScope.h` | native Vulkan NGX Stage 1 admission/observations and scoped Color loan; the recording implementation lives in `DlssNrFeature_Vk.cpp`. No binding replay; one outstanding recording, conservative layout/ownership admission, no Stage-0 fallback. See [design](../../docs/dlssnr/design/nr-vk-pre-upscale.md); DOOM Eternal/Proton qualification remains pending. |
| `DlssNr_VkPresentHost.h/.cpp`, `DlssNr_VkPresentRegistry.h`, `DlssNr_VkPresentTransport.h`, `DlssNr_VkPresentNr.h` | the Vulkan present host (`[DlssNr] VulkanPresentHost`): its own interception of Vulkan creation, queue calls and present, the records and lines, the round trip through a work image of its own, and (stage 3) the model on SDR frames on the way, with the device's extensions and bufferDeviceAddress added at creation; `../../docs/dlssnr/design/nr-vulkan-present-host.md` |
| `DlssNr_VkPresentModel.h` (in `DlssNrFeature_Vk.cpp`), `DlssNr_VkModelOwner.h` | the present host's own model per device (cold, zero guides, completion from the host's fences) beside the after-upscale route's, and the one owner of the model in the process the two ask (the after-upscale route wins; once it has not asked for 10 s the host takes the model back, draining the device's queues behind fences of its own before the route's objects are freed) |
| `DlssNr_VkPresentFg.h` | the present host beside frame generation (stage 4): which presents frame generation makes or takes and what the host does with them until the pacer experiment is run in games (untouched, the model stood down; or the round trip without NR with `[DlssNr] VulkanPresentFgTransport`), Streamline's log messages classified, and the pacer trace (`[DlssNr] VulkanPresentTrace`); `../../docs/dlssnr/design/nr-vulkan-present-host.md`, "Stage 4" |
| `DlssNr_WindowHost.h/.cpp` | NR on any window's seam: `RetoqueWindow_Version/Begin/Present/End`, exported outside `Source.def` and inert unless the process set `RETOQUE_WINDOW_HOST=1` (only `RetoqueWindowHost.exe` does); Present runs `RunPresentPass(swapchain, queue, false)` on the host's own swapchain, refuses while OptiScaler wraps a swapchain, owns nothing. See [design](../../docs/dlssnr/design/nr-anything.md) and [the host](../window_host/README.md); host-tested only |
| `DlssNr_VkPresentBuild.h` | the present host's model built off the present path (the build's state machine; the builder thread itself is in `DlssNrFeature_Vk.cpp`), and the stall watchdog's activity table and owner-tracking locks; `../../docs/dlssnr/design/nr-vulkan-present-host.md`, "Off the present path" |
| `DlssNr_PresentHdr.h` | the HDR present conversion's numbers -- ST 2084, the Rec.2020/Rec.709 matrices, the 203-nit SDR white, the bypass slack, the stabilizer's HDR10 unit -- and a float64 reference of the shader's maths, tested by `tests/nr-hdr-math` |
| `DlssNr_SwapchainColour.h/.cpp` | the D3D12 present route's per-window record of each swapchain's colour space and the format it was set for, kept from the wrapped swapchain's calls (DXGI has no `GetColorSpace1`) |
| `DlssNr_PresentGuideIdentity.h` | whether a capture in the present guide ring (`DlssNr_PresentGuideRing.h`) is the frame being presented: the stamp, the eight rules, the presenting-swapchain registry, and the per-window record. Step 1 enforces identity refusals in both present consumers; the lag limit (`kLag = 1`) is enforced only at the game's own D3D12 Present boundary, not the lower wrapped/FG entries or the D3D11 bridge; `../../docs/dlssnr/design/present-real-guides.md`, tested by `tests/nr-present-guide-identity` |
| `DlssNr_PictureFit.h` | whether an upscaler's output is the presented picture's size, its shape at another size, or neither; used by the identity's rule 2 and by `DlssNr_Dx11Guides.h` |
| `DlssNr_Enlarge.h` | Transfer 2's rules as pure functions: what the resolve is sent and why, the Vulkan 2 -> 1 mapping, the menu's index table, when the private SR's history resets; `../../docs/dlssnr/design/dlss-enlargement.md`, tested by `tests/nr-enlarge` |
| `DlssNr_DeviceMatch.h` | which device a resource belongs to under a wrapper layer (ReShade, Streamline proxies): the D3D12 routes take their device from the command list or queue, and a resource may report another interface on the same adapter; after jlrouzies' `1c63318d` / `6724d677` (GPL-3.0); `../../docs/dlssnr/design/dx12-robustness.md`, tested by `tests/nr-wrapped-device` |
| `DlssNr_SlNativeNr.h` | the game's own NR through Streamline 2.14's `sl.dlss_nr` (feature 1004; constants cited from Streamline v2.14.1, not in the vendored 2.11.1): the hooks note an accepted evaluate, a load request and the uplift tags; every route stands down while the game's NR runs and for 5 s after, counted and logged, with a panel line. Header-only; `../../docs/dlssnr/design/streamline-native-nr.md`, tested by `tests/nr-sl-native-nr` |
| `DlssNr_SlTagInventory.h` | which buffers the game tags for Streamline: a process-latched, log-only observation of its declarations, armed at hook time with NR on; it validates no contents and supplies no HUD-less or UI-alpha composition; `../../docs/dlssnr/design/sl-tag-inventory.md`, tested by `tests/nr-sl-tag-inventory` |
| `DlssNr_GpuTiming.h/.cpp`, `DlssNr_PresentCpuTiming.h` | `[DlssNr] GpuTiming`: independent fence-confirmed GPU sample regions (Dispatch/model, Present and its Dispatch split, guide capture, HDR conversion), each with its own pool and sampling phase, and a separate steady-clock CPU stream of the Present route's recording, submission and existing waits; never sum nested/overlapping regions or add CPU waits to GPU time; `../../docs/dlssnr/design/gpu-timing.md`, tested by `tests/nr-gpu-timing` and `tests/nr-timing-boundary` |
| `DlssNr_MultiView.h` | several views in one colour allocation within a frame (multi-monitor, split screen): detected, and every evaluate stood down, counted; janblade's `1105908f` detector only (GPL-3.0), no view pick or per-view model; `../../docs/dlssnr/design/dx12-robustness.md`, tested by `tests/nr-multi-view` |
| `DlssNr_Pictures.h`, `DlssNr_PictureGate.h` | several live DLSS features in a game (a menu preview next to the world): NR follows one main picture, by first, clearly larger, release or quiet, and every other feature is left as it is before any NR state sees it; views on main's colour allocation go on to the multi-view rule; idea from janblade #285 (GPL-3.0), no code taken; `../../docs/dlssnr/design/main-picture.md`, tested by `tests/nr-main-picture` |
| `DlssNr_UntrackedRetire.h` | the default (untracked) D3D12 retirement path's GPU-completion decision rule: the 32-tick evaluation countdown plus a per-device `ID3D12Fence` signaled after each successful D3D12 `Present` (`completedValue >= parkedSerial + 1`), `UINT64_MAX`/device-removed retention, and live-device count-only fallback logged once at `INFO`; `../../docs/dlssnr/design/chain-in-flight.md`, tested by `tests/nr-untracked-retire` (host-tested only, unvalidated on GPU) |
| `DlssNr_FenceProgress.h` | what an `ID3D12Fence`'s completed value proves: completed, pending or removed. `UINT64_MAX` is a removed device's answer, not a value a queue reached, so nothing waiting on it is released or reused. The D3D12 present lists (allocator reuse, the idle wait, the retired HDR textures, a refused `Signal`) and the native D3D11 guide transport's drain decide through it; tested by `tests/nr-present-fence` and `tests/nr-dx11-native-guides` (host-tested only, no device was removed on a GPU) |
| `DlssNr_PrivateSr.h/.cpp` | Transfer 2's private DLSS Super Resolution, the NGX half: its own parameter table and handle through `NVNGXProxy`, created and evaluated with wilsjo2's parameters |
| `shaders/dlssnr/DlssNr_Dx12_PresentGuides.cpp` | D3D12 present guide capture, identity and bridge consumption; shared state remains in the core renderer |
| `shaders/dlssnr/DlssNr_Dx12.h/.cpp` | the pass: forwarder loading, feature lifetime, the evaluate path, encode/resolve orchestration, capture |
| `shaders/dlssnr/DlssNr_Common.h` | the constant buffer, shared by the host and the shader |
| `shaders/dlssnr/precompile/dlssnr.hlsl` | **the live shader**: encode (scale and sRGB-encode with a soft knee), area downsample, resolve (RenoDX's two-branch composition, OkLab hue correction, AP1 clamp, the guard) |
| `shaders/dlssnr/precompile/DlssNr_Shader.h`, `DlssNr_Shader_Vk.h` | that shader compiled, as bytes (D3D12 and Vulkan). The other passes' bytecode sits beside it, one `DlssNr_<Pass>_Shader.h` each: `Cadence`, `DetailStats`, `Guides`, `MotionProbe`, `PeripheryColour`, `PeripheryGuides`, `PeripheryUnpack`, `PresentHdr`, `Pulse`, `Stabilizer`, `UiMask` (the optional ones are made from their `.hlsl` by the command at the top of each) |
| `shaders/dlssnr/precompile/DlssNr_OriginalInTarget_Shader.h` | the D3D12-only keepless permutation of `dlssnr.hlsl` (`NR_ORIGINAL_IN_TARGET`), chosen per frame by the gate in `DlssNr_Dx12.cpp`: the encode omits `gKeep` and the resolve reads the original from `gTarget`. The default DXIL and SPIR-V remain separate and unchanged; `../../docs/dlssnr/design/original-in-target.md`, tested by `tests/nr-dispatch` and `tests/nr-invariants` |
| `shaders/dlssnr/DlssNr_Stabilizer_Dx12.h/.cpp`, `precompile/dlssnr_stabilizer.hlsl` | the output stabilizer, off by default; `../../docs/dlssnr/design/output-stabilizer.md` |
| `shaders/dlssnr/DlssNr_PresentHdr_Dx12.h/.cpp`, `precompile/dlssnr_present_hdr.hlsl` | HDR10 and scRGB at present (`[DlssNr] HdrPresent`, off by default): the decode into linear Rec.709 before the composition and the encode back with the original as reference after it, on the D3D12 present route and the D3D11 bridge; DXIL only (the Vulkan present host has its own HDR10/scRGB conversion with the same `HdrPresent` key, `DlssNr_VkPresentNr.h` `PlanColour` and `DlssNrFeature_Vk.cpp`), the bytecode header is optional (`__has_include`); `../../docs/dlssnr/design/hdr-present-conversion.md` |
| `DlssNr_Cadence.h`, `shaders/dlssnr/DlssNr_Cadence_Dx12.h/.cpp`, `precompile/dlssnr_cadence.hlsl`, `precompile/dlssnr_cadence_rule.h` | model cadence, off by default: the model every Nth frame, its edit carried along the motion in between, and its smoothing (each new answer walked in over the interval, the shown light rate-limited); the bytecode header is optional (`__has_include`); `../../docs/dlssnr/design/model-cadence.md`, `../../docs/dlssnr/design/cadence-smoothing.md` |
| `DlssNr_DetailStability.h`, `shaders/dlssnr/DlssNr_DetailStability_Dx12.h/.cpp`, `precompile/dlssnr_detail_stability.hlsl`, `precompile/dlssnr_detail_stability_rule.h` | detail stability (`[DlssNr] DetailStability`, off by default): a temporal filter on the model's edit (log of answer over input), history reprojected with the game's motion vectors, clipped to the current 3x3 and rejected where the input moved under it, alpha 0.15, with an optional exact hold of repeated input frames; display only, D3D12 only, with the game's guides; not the dead end below, and it does not reverse it; `../../docs/dlssnr/design/detail-stability.md`, tested by `tests/nr-detail-stability` |
| `DlssNr_LightLimit.h` | the light limiter at any cadence (`[DlssNr] LightLimiter`, off by default): the cadence smoothing's light limiter on the answer of any frame, whole-picture (1) or per 32 px tile (2, Skynizz's anti light pop-in); the gate that says on which frames it runs and when it starts over, and the regional numbers; the passes are modes 10 to 12 of `dlssnr_cadence.hlsl` on a light-only `DlssNr_Cadence_Dx12`; D3D12 only; `../../docs/dlssnr/design/light-limiter.md`, tested by `tests/nr-light-limiter` |
| `DlssNr_ExposureGovernor.h` | the exposure governor (`[DlssNr] ExposureGovernor`, off by default): the white point applied from the game's exposure (`WhitePointSource=1`) moved at 4 stops/s up and 0.5 down with a hysteresis hold, a hold on unreadable frames and a re-prime on the game's reset; pure, host-side, D3D12 only, and it turns the shader's zero-latency read off while on; `../../docs/dlssnr/design/exposure-governor.md`, tested by `tests/nr-exposure-governor` |
| `DlssNr_FrameBreaks.h` | frame breaks: a tracker of frames the pass skipped between frames it ran on (counted and logged; `[DlssNr] SkipStandDown`, off by default, holds the pass off for 1 s on an alternation) and a counter of history resets sent to the model by cause (logged every 10 s); pure, D3D12 only; `../../docs/dlssnr/design/frame-breaks.md`, tested by `tests/nr-frame-breaks` |
| `DlssNr_DetailStats.h`, `shaders/dlssnr/DlssNr_DetailStats_Dx12.h/.cpp`, `precompile/dlssnr_detail_stats.hlsl` | in-game detail and temporal stability metrics ("Measure detail") across 60 evaluations on a still scene; the bytecode header is optional (`__has_include`); `../../docs/dlssnr/design/detail-measure.md` |
| `DlssNr_MotionProbe.h`, `shaders/dlssnr/DlssNr_MotionProbe_Dx12.h/.cpp`, `precompile/dlssnr_motion_probe.hlsl` | zero-motion detection: a 32x32 probe of the game's depth and motion every eighth evaluate with its guides, read back without a wait; two readings of an all-zero field while depth moved past jitter call the vectors dead, and `ZeroGuideReset` then drops the model's history on them as on zero guides. The bytecode header is optional (`__has_include`); `../../docs/dlssnr/design/zero-motion-detection.md`, tested by `tests/nr-zero-motion` |
| `DlssNr_VkMotionProbe.h`, `shaders/dlssnr/DlssNr_MotionProbe_Vk.h/.cpp`, `precompile/DlssNr_MotionProbe_Shader_Vk.h` | the same probe on the Vulkan after-upscale route, from the same HLSL under `VK_MODE`: four readback slots each exclusive to the recording that reserved it (refused for a recording that may run twice at once), retired through the recording registry, a sentinel for recordings that never ran, probes fed in recording order, and a verdict that acts only on the device it was read on while the probe observes the frames. Standard-library route state, a plain-handle pass; the SPIR-V header is optional; `../../docs/dlssnr/design/zero-motion-detection.md`, "Vulkan", tested by `tests/nr-vk-zero-motion` (host only) |
| `DlssNr_PresentReset.h` | pending game-camera resets for the D3D12/bridge present routes: constants/NGX/capture signals survive guide refusal and abandoned recording, acknowledged on a submitted model frame; no GPU resources; [contract](../../docs/dlssnr/design/scene-cut-detection.md#camera-reset-forwarding-2026-11-26), `tests/nr-present-reset` |
| `DlssNr_SceneCut.h` | scene-cut detection, phase 1: the pure rule (rank incoherence at the best global shift, breadth, distribution, polarity), its hysteresis and the late/shadow reset request, for a cut the game did not flag. Not called by the renderer yet; `../../docs/dlssnr/design/scene-cut-detection.md`, tested by `tests/nr-scene-cut` |
| `DlssNr_Pulse.h`, `shaders/dlssnr/DlssNr_Pulse_Dx12.h/.cpp`, `precompile/dlssnr_pulse.hlsl` | the pulse metric (`[DlssNr] PulseMetric`, off by default): the light step per frame, model frames against carried ones, from one small reduction a frame; the bytecode header is optional (`__has_include`); `../../docs/dlssnr/design/pulse-metric.md` |
| `shaders/dlssnr/DlssNr_GuideMatch.h`, `DlssNr_GuideMatch_Dx12.h/.cpp`, `precompile/dlssnr_guides.hlsl` | below the frame's size: depth and motion point-resampled to the model's working size, and the motion-vector scale for the texture handed over; the bytecode header is optional (`__has_include`); `../../docs/dlssnr/design/reduced-scale-guides.md` |
| `shaders/dlssnr/DlssNr_GuideMatch_Vk.h/.cpp`, `precompile/DlssNr_Guides_Shader_Vk.h` | the same resample on the Vulkan after-upscale route, from the same HLSL under `VK_MODE` (push constants, four bindings, no sampler): the pure rules for which of the game's views it may read and what the outputs need, and the pass, a plain handle bundle freed only after a drain and abandoned with a lost device; its SPIR-V header is required; where the resample is wanted and cannot run the route refuses the frame rather than hand over frame-size guides; `../../docs/dlssnr/design/reduced-scale-guides-vk.md`, tested by `tests/nr-vk-guides` and, on a real device, `tests/guide-match-vk` |
| `shaders/dlssnr/DlssNr_Periphery.h`, `DlssNr_Periphery_Dx12.h/.cpp`, `precompile/dlssnr_periphery_warp.h`, `precompile/dlssnr_periphery.hlsl` | peripheral compression, off by default: the model's input packed denser in the centre than at the edges, the guides packed with it, the answer unpacked onto the uniform grid before the resolve; D3D12 only; the three bytecode headers are optional (`__has_include`); `../../docs/dlssnr/design/peripheral-compression.md` |
| `DlssNr_PassClamp.h`, `shaders/dlssnr/DlssNr_PassClamp_Dx12.h/.cpp`, `precompile/dlssnr_pass_clamp_rule.h`, `precompile/dlssnr_pass_clamp.hlsl` | D3D12 interpass clamping and `PassFeedback` (`[DlssNr] PassClamp`, `PassFeedback`, off/1.0 by default): hue-preserving `CubeScaleResidual`, `NaN`/`Inf` proxy fallback and two-scratch ping-pong across 2..10 sequential passes; bytecode header optional (`__has_include`); `../../docs/dlssnr/design/2026-11-22-interpass-clamp.md`, tested by `tests/nr-pass-clamp` |
| `DlssNr_SavedPresets.h/.cpp`, `DlssNr_SavedPresetsMenu.cpp` | Named presets of the settings that decide NR's picture and cost (`nr-presets/<name>.ini` beside the DLL) and their menu section; from wilsjo2 `e468b65d` through ShyVortex `a20d827a`, `ef6afa9c` (GPL-3.0); `../../docs/dlssnr/design/2026-12-22-saved-presets.md`, tested by `tests/nr-saved-presets` |
| `DlssNr_Reapply.h`, `shaders/dlssnr/DlssNr_Reapply_Dx12.h/.cpp`, `precompile/dlssnr_reapply_rule.h`, `precompile/dlssnr_reapply.hlsl` | D3D12 passes that repeat the last model pass's change instead of running the model (`Reapply` in `[DlssNr.PassN]`, `[DlssNr] ReapplyGain`, off by default): which passes, how many model calls remain, which texture a run writes; bytecode header optional (`__has_include`); `../../docs/dlssnr/design/2026-12-22-reapply-pass.md`, tested by `tests/nr-reapply` |
| `DlssNr_Dejitter.h`, `shaders/dlssnr/DlssNr_Dejitter_Dx12.h/.cpp`, `precompile/dlssnr_dejitter_rule.h`, `precompile/dlssnr_dejitter.hlsl` | D3D12 post-upscale motion-vector de-jittering (`[DlssNr] DejitterMotionVectors`, off by default): removes `(jitterNow - jitterPrev) / mvScale` from consecutive `MVLowRes + MVJittered` motion buffers before NR reads them and resets on sequence or contract breaks; bytecode header optional (`__has_include`); `../../docs/dlssnr/design/2026-11-22-dejitter-motion-vectors.md`, tested by `tests/nr-dejitter` |
| `DlssNr_PostAdjust.h`, `shaders/dlssnr/DlssNr_PostAdjust_Dx12.h/.cpp`, `precompile/dlssnr_post_adjust_rule.h`, `precompile/dlssnr_post_adjust.hlsl` | post-NR picture adjustments (`[DlssNr] PostExposure..PostSaturation`, all 0 = off): janblade's F5LUT adjustment kernel reduced to its kernel (no LUT stack), applied analytically in one small D3D12 compute pass over the composed output, SDR and linear HDR; bytecode header optional (`__has_include`); `../../docs/dlssnr/design/post-adjust.md`, tested by `tests/nr-post-adjust` |

### Vulkan core and storage admission

`DlssNr_VkCore.h` tracks the shared driver's device/start-stop generation; `DlssNr_VkActivity.h`
publishes recent successful native compositions for the menu. `DlssNr_VkStorage.h` records the
effective formatless-write capability at observed device creation: enabled feature or device 1.3/flags2
with per-format checks. `DlssNr_VkStorageRequest.h` requests the supported feature on copies only for
NR-enabled game devices that need it (owner decision 2026-11-26). Missing observation refuses pipelines. These are metadata contracts, not GPU retirement.
See [the 2026-11-26 design entry](../../docs/dlssnr/design/nr-vulkan-present-host.md#shared-core-and-shader-format-bookkeeping-2026-11-26)
and [host tests](../../tests/nr-vk-core/README.md), including the remaining concurrent-NGX-call risk.

### Editing the shader

`dlssnr.hlsl` is **precompiled**; editing it alone changes nothing. Rebuild **both** targets and
both headers (`../../docs/dlssnr/design/DEVELOPMENT.md` invariant 6 is the authority):

```
cd retoque/shaders/dlssnr/precompile
../../../../OptiScaler/shaders/shader_tools/dxc.exe -T cs_6_0 -E CSMain -O3 -Qstrip_debug -Qstrip_reflect dlssnr.hlsl -Fo DlssNr_Shader.cso
../../../../OptiScaler/shaders/shader_tools/dxc.exe -spirv -T cs_6_0 -E CSMain -O3 -Qstrip_debug -D VK_MODE -Cc -Vi dlssnr.hlsl -Fo DlssNr_Shader_Vk.spv
python ../../../../OptiScaler/shaders/shader_tools/create_header.py DlssNr_Shader.cso DlssNr_Shader.h DlssNr_cso
python ../../../../OptiScaler/shaders/shader_tools/create_header.py DlssNr_Shader_Vk.spv DlssNr_Shader_Vk.h dlssnr_spv
../../../../OptiScaler/shaders/shader_tools/dxc.exe -T cs_6_0 -E CSMain -O3 -Qstrip_debug -Qstrip_reflect -D NR_ORIGINAL_IN_TARGET dlssnr.hlsl -Fo DlssNr_OriginalInTarget_Shader.cso
python ../../../../OptiScaler/shaders/shader_tools/create_header.py DlssNr_OriginalInTarget_Shader.cso DlssNr_OriginalInTarget_Shader.h DlssNr_OriginalInTarget_cso
```

The last two build the D3D12-only keepless permutation (`../../docs/dlssnr/design/original-in-target.md`); the
default build must stay byte-identical when the shader changes for it.

On Linux run `dxc.exe` under the msvc-wine prefix (`WINEPREFIX=~/.local/opt/msvc-wineprefix wine
...`), and not while a build is using it. The committed `.cso` is DXIL from dxc `cs_6_0`; an older
revision of this section said fxc `cs_5_0`, which no longer reproduces it. `tests/nr-invariants`
checks that each header is exactly the bytecode beside it; that the bytecode is the compile of the
current `.hlsl` is yours to check.

### Vulkan pair-capture snapshot shader

This Vulkan-only pass has its own HLSL source and does not change the shared NR cbuffer or shader.
From the repository root, using native Linux DXC (or the recipe above's Windows DXC under the build-prefix lock):

```bash
dxc -spirv -T cs_6_0 -E CSMain -O3 -Qstrip_debug -D VK_MODE -Cc -Vi retoque/shaders/dlssnr/precompile/dlssnr_pair_capture.hlsl -Fo retoque/shaders/dlssnr/precompile/DlssNr_PairCapture_Shader_Vk.spv
python3 OptiScaler/shaders/shader_tools/create_header.py retoque/shaders/dlssnr/precompile/DlssNr_PairCapture_Shader_Vk.spv retoque/shaders/dlssnr/precompile/DlssNr_PairCapture_Shader_Vk.h dlssnr_pair_capture_spv
spirv-val --target-env vulkan1.0 retoque/shaders/dlssnr/precompile/DlssNr_PairCapture_Shader_Vk.spv
```

The 2026-11-04 artifact used native DXC `1.10.2605.37` (`c4d8f4f9`). Keep source, SPIR-V and header together;
never format the generated header. A host compilation or SPIR-V validation is not GPU qualification.

## Attribution

The colour composition -- the two-branch luminance ratio, the OkLab hue correction and the blend
between a luminance-only result and the model's own colour -- is **taken from RenoDX's DLSS 5 addon
by clshortfuse** (https://github.com/clshortfuse/renodx). It is their design, reimplemented here with
different names; that does not make it ours. See `Licenses/RenoDX_ATTRIBUTION.txt`, which must carry
their upstream licence text before any build is distributed.

What is not theirs: the OkLab matrices are Bjorn Ottosson's published constants, and the AP1, sRGB
and PQ transforms are standard colour science.

Peripheral compression's mapping -- the rational radius curve, its inverse and the per-axis budget split --
is **PeripheralWarp's, by Yuri Grib (BeliyG3)** (https://github.com/BeliyG3/optimizer-fps-dlss5, MIT),
ported verbatim through **wilsjo2's** OptiScaler-DLSSNR-PreSR-Multipass v0.8.91 (GPL-3.0), whose integration
-- packing the colour, depth and motion, unpacking the answer -- is the shape this one follows, and whose
extent and validity rules are ported too. `Licenses/PeripheralWarp_LICENSE.txt` carries the MIT text and
says which parts are theirs.

The output stabilizer's gate -- the 3x3 input box held against an anchor from when the pixel last moved
-- is **taken from DLSS5-Feeder's `feed_hold12.h` by Jean-Laurent Rouzies**
(https://github.com/jlrouzies-fr/DLSS5-Feeder, MIT). `Licenses/DLSS5-Feeder_LICENSE.txt` carries their
licence and says which parts are theirs.

Detail stability's filter (`[DlssNr] DetailStability`, off by default) -- the log edit's history reprojected with the game's
vectors, clipped to the current 3x3, rejected where the input left the current 3x3 range, alpha 0.15 -- is **DLSS5-NR-Nexus's
"Detail stability" temporal filter by williamstosh** (https://github.com/williamstosh/DLSS5-NR-Nexus, MIT, commit
`8fabd388e9`; `Licenses/NRNexus_LICENSE.txt`), its exact repeat is **DLSS5-Feeder's `RESTORE_HOLD_REPEATS`** (MIT,
`Licenses/DLSS5-Feeder_LICENSE.txt`), and the near binary rejection band is A-ENTROPY's note (GPL-3.0). NeuralScreen's idea
(PolyForm Strict) was read; no code of it was.

The light limiter at any cadence (`[DlssNr] LightLimiter`, off by default) -- the regional form: the cadence smoothing's
light limiter per tile, the edit's regional light held to 0.75 stops a second where the tile's own light held still, let go
by a real change or by motion -- is the idea of **Skynizz's anti light pop-in** (optiscaler-dlss5 v1.2.1, GPL-3.0,
https://github.com/Skynizz/optiscaler-dlss5), with A-ENTROPY's "lamp breathing" measurement behind it
(https://github.com/A-ENTROPY/magpie-dlss5-amd, GPL-3.0). No code of either is ported.

The exposure governor's rule (`[DlssNr] ExposureGovernor`, off by default) -- the applied divisor rate-limited toward a fresh
estimate, 4 stops/s up and 0.5 down, the 0.15 / 0.02 stop hysteresis hold, the hold on a frame that cannot be read, the
re-prime on the game's reset, one state per stream -- is **DLSS5-NR-Nexus's normalization governor by williamstosh**
(https://github.com/williamstosh/DLSS5-NR-Nexus, MIT, commit `8fabd388e9`). `Licenses/NRNexus_LICENSE.txt` carries their
licence and says which parts are theirs.

Model cadence's carry -- the depth mismatch, the colour gate, the validated motion chain, the 9-tap
acceptance, the ring fill and its "no match, no fill" rule, the off-picture vectors handed to the model
-- is **taken from BeliyG3's optimizer-fps-dlss5 by Yuri Grib**
(https://github.com/BeliyG3/optimizer-fps-dlss5, MIT). `Licenses/OptimizerFps_LICENSE.txt` carries their
licence and says which parts are theirs.

Highlight recovery (`[DlssNr] HighlightRecovery`, off by default) -- the max-channel smoothstep on the
exposed frame times the smoothstep on what the model was shown, blended back toward the frame, with its
thresholds -- is **NVIDIA's, from RTX Remix's DLSS-NR integration**
(https://github.com/NVIDIAGameWorks/dxvk-remix, commit `ecf646d3ea`; per-file MIT-style grant, repository
zlib). `Licenses/RTXRemix_ATTRIBUTION.txt` carries both texts and says which part is theirs;
`../../docs/dlssnr/design/hdr-highlight-recovery.md` is the analysis.

Interpass clamping and `PassFeedback` (`[DlssNr] PassClamp` and `PassFeedback`, off/1.0 by default) --
clamping each chained pass's output hue-preservingly against that pass's own input, sanitizing `NaN`/`Inf`
to that input, and keeping same-temporal-age hand-offs across 2..10 passes -- are adapted from
**janblade's OptiScaler-F5-DLSSNR-Multipass** (https://github.com/janblade/OptiScaler-F5-DLSSNR-Multipass,
PRs #7, #18, #41, #55, #61; GPL-3.0), building on **hhkbble's** `CubeScaleResidual`;
`../../docs/dlssnr/design/2026-11-22-interpass-clamp.md` is the analysis.

Re-applying a pass's change (`Reapply` in `[DlssNr.PassN]`, off by default) and its 0.81 gain are
**wilsjo2's** (OptiScaler-DLSSNR `4016cd4b`, GPL-3.0), taken through **ShyVortex's** port (`eda033bf`,
`73ccb0bf`, `ad5407b3`, `6d3c1f6b`); `../../docs/dlssnr/design/2026-12-22-reapply-pass.md` says what differs here.

Post-upscale motion-vector de-jittering (`[DlssNr] DejitterMotionVectors`, off by default) -- removing the
render-frame camera jitter step `(jitterNow - jitterPrev) / mvScale` from `MVLowRes + MVJittered` vectors
and re-priming history across sequence gaps, cuts and contract changes -- is adapted from **kkyleeb21's
OptiScaler_DLSSNR** (https://github.com/kkyleeb21/OptiScaler_DLSSNR, `research/dlssnr-internal-scaling-d18`,
GPL-3.0); `../../docs/dlssnr/design/2026-11-22-dejitter-motion-vectors.md` is the analysis.

## Why a forwarder DLL exists

The model's snippet resolves the module that owns its caller's return address and refuses any whose
path does not contain `nvngx.dll`. The forwarder (`nvngx.dll_dlssnr.dll`, ~115 KB) exists only to
satisfy that check. It contains no NVIDIA code, is part of the solution, and builds with everything else.

The forwarder satisfies the model's caller-path check on the default D3D12 route and on native Vulkan.
`ModelLoader=direct` makes the D3D12 calls from OptiScaler and adapts the model's caller-path imports; that
route needs no forwarder. The D3D11 probe still uses the forwarder. `ModelFile` selects the user-supplied
model file at startup; it does not select the caller module.

## Design notes worth knowing before changing anything

- **Ratio composition, not a delta.** The model is shown an encoded proxy; what it returns is
  composed back as a ratio against the original's luminance, scaled by a measured slope, with the
  chroma added. Composing it additively — which earlier revisions did — discards the model's
  behaviour in highlights and makes every arrangement look alike. At strength zero the frame is
  bit-identical, always. Since 2026-09-29 that is a branch to the kept frame, taken before anything
  the model returned is read: the composition reducing to the frame was not exact (0 x NaN is NaN,
  `x / w * w` is not always `x`), and the replace decodes and the colour boost above 1 did not reduce
  to it at all.
- **Signed values survive the pass.** Scene-linear HDR carries negative channels after a wide-gamut
  transform, and scRGB by definition. The encode used to keep the frame with them clamped to zero, so
  they were gone even at strength zero or with `ApplyModel` off. The kept copy is now the frame value
  for value; the composition still works on the non-negative frame it always saw, and the negative part
  is added back after it (sqmq13's `3fd08a94`, adapted). A frame with nothing negative is unchanged.
- **Create-time and live parameters.** The preset (the weight set) is read when the feature is
  built, so a preset change rebuilds it after a settle, as do resolution and placement. Style,
  intensity, local structure and tone, skin and the auto mask are read at every evaluate and apply
  without a rebuild (`748f8896`); a change pulses a history reset. That was once measured the other
  way, and the README said so; the RenoDX trace in neural-amd
  (`handoffs/RESULTADO-nvidia-preset-style-ets2-20260921.md`) shows the model taking a Style change
  with no CreateFeature and logging its own "reset temporal history ... after control change", and
  with the model's diagnostics now in `OptiScaler.log` (`DlssNr_ModelLog`) a session shows it
  directly. The driver's parameter block is not the SDK header's vtable (floats sit at slot 6); the
  forwarder probes it. Rebuilding every frame exhausts the driver's latches and the feature stops
  responding until the process restarts, which is why the rebuild is debounced.
  A colour format change alone rebuilds nothing since 2026-09-29: the feature is never told a format,
  so only the format-bound surfaces follow it, and the set for the format being left is kept aside and
  swapped back when it returns (FF7 Rebirth alternates R11G11B10 and RGBA16F on cutscene cuts and paid
  a feature creation on each; hhkbble's `f55d655a`). History is reset on the flip.
- **Never free under the GPU.** Retirement retains each generation and its recorded uses. The tracked
  D3D12 path requires Submission settlement in addition to its minimum retention; cancellation,
  completed orphans and bounded replay aging have distinct rules. Since 2026-11-17 (host-tested only,
  unvalidated on GPU), the default untracked D3D12 path (`DlssNr_UntrackedRetire.h`) keeps its 32-tick
  evaluation countdown and also requires a per-device `ID3D12Fence` signaled on the swapchain's present
  queue after each successful `Present` to reach `parkedSerial + 1` (`UINT64_MAX` and device removal
  retain; live devices with no single present-queue fence log once at `INFO` and fall back to the
  evaluation count, which still does not cover unpresented recordings or command-list replay). Internal
  feature creation uses its existing queue/fence discipline. Since 2026-11-18 (host-tested only) the
  present lists' own fence follows the same rule (`DlssNr_FenceProgress.h`): a removed device is not a
  finished list, so no present allocator is reset and no retired HDR texture or synthesized-motion
  estimator is released on it; they are kept, said once, and the present pass stops. Since 2026-11-20
  (host-tested only) raising the passes after one-pass NR on the upscaler's output frees nothing either:
  that generation has no submission evidence, so it leaves the retirement list and stays in video memory
  until the process ends, and tracking starts on fresh objects. See
  [chain-in-flight](../../docs/dlssnr/design/chain-in-flight.md) and
  [submission tracking](../../docs/dlssnr/design/submission-tracking.md); elapsed frames alone
  must not be treated as proof that tracked GPU work is done.
- **One lock.** Every caller is on the game's render thread now, but the D3D11-on-D3D12 bridge
  enters from its own call site, and the lock is CPU-side on a path that already records command
  lists. It was added after a period of crashes that looked random and were not.
- **Ours is not the game's.** What the module creates through the game's D3D12 device passes the same
  creation hooks as the game's own resources, and the exposure scan looks there for a small UAV shaped
  like an exposure. `ScopedInternalResourceCreation` (`OptiScaler/State.h`: a counter on the creating
  thread, no lock, read only by the scan and the log-only present depth observer, neither of which
  registers anything with resource tracking or HUDfix) marks ours. `Dispatch` holds it from its admission checks to
  its end, which covers the meter, the passes it builds, the model's `CreateFeature` and
  `EvaluateFeature` and every view made per frame; the allocators other routes reach open their own
  (`CreateScratch`, `CreatePreUpscaleScratch`, `ZeroGuides`, the MFG presenter). Before 2026-11-19 only
  the periphery and UI-mask passes did: a PCSX2 session with no UAV of its own spent 32 of its 40
  near-miss lines on them, and the enlargement's 1x1 exposure texel and cadence smoothing's 4x1 light
  state and 16x16 light grid pass the scan's filter. A new allocation belongs inside a scope;
  `tests/nr-exposure-scan` guards the sites. Host-tested only; a library's own allocations when the
  game calls it directly (FFX's swapchain) are still outside any scope.
- **Temporal filtering of the model's answer was measured to be a dead end** (twice, including with
  a trained DLAA pass): the model re-decides detail with the framing, so old answers do not belong
  to new frames. There is no accumulator; the composition is re-anchored to the model every frame
  instead, which is what makes it steady.
  The output stabilizer (`../../docs/dlssnr/design/output-stabilizer.md`) is not that and does not reopen it: it is gated
  by the model's *input* and reprojects nothing, so a pixel whose input changed shows the current answer
  that frame, and only pixels the game left alone keep what was shown.
  Model cadence (`../../docs/dlssnr/design/model-cadence.md`) is not that either, and does hit this dead end in motion: it
  is an FPS option that moves the last answer onto the frames between model calls, stores and carries no blend of
  two answers, and is off by default because it costs stability in motion. Its smoothing
  (`../../docs/dlssnr/design/cadence-smoothing.md`) is the one place two answers meet in
  a pixel: what is shown walks from one answer to the next over the interval, finite and never fed back, gated by the
  carry's acceptance -- the experiment `model-cadence.md` deferred, measured with the pulse metric.
  CadenceSmoothing is separately opt-in (default false) and acts only while cadence is active. When enabled, the
  shown contribution walks toward the new answer over the interval; the stored model edit/history is not a
  temporal blend.
  Detail stability (`../../docs/dlssnr/design/detail-stability.md`, 2026-11-22, opt-in, **not measured here**) is a new experiment on
  the same question, with the two things the old attempts lacked: the history is clipped to the current 3x3 and thrown away where
  the input moved under it. It does not reverse this record; the record stands until a measurement says otherwise.
- **The model's own UI correction went with it.** It only ever acted on a UI layer the game tagged
  through Streamline, which almost no title does, and it could not be shown to change anything when
  one did. Removing it removed the Streamline tag hook as well, so the module no longer touches that
  file at all. The model is created with the parameter at its own default.
  Since then (2026-11-03 source), Streamline hooks observe the game's native NR and maintain a log-only tag
  inventory (`DlssNr_SlNativeNr.h`, `DlssNr_SlTagInventory.h`). They do not yet supply the planned
  HUD-less/UI-alpha composition paths.
- **HUD detection was tried and removed.** Measured with grain, chromatic aberration and depth of
  field all off, a static HUD pixel still scored 0.31 on the "did not change" test, because game
  interfaces are translucent and animated. Separation from the world was 2.5:1 — not a detector at
  any threshold. The interface is safe because the pass runs before it is drawn, not because
  anything looks for it.
  That last sentence holds only where the pass runs before the HUD is drawn. HUD handling depends on
  placement and the available mask/input. A Present pass sees the already composed frame and may edit the
  HUD; running before frame generation does not mean running before HUD drawing. The rejected heuristic HUD
  detector remains rejected.
- **The split pipeline was removed.** It ran Ray Reconstruction at 1:1, the model on that frame,
  then an internal Super Resolution pass to the target size, to give the model a real temporal
  accumulator behind it. It was removed once the plain path did the same job — but note that the
  plain path had a bug that stopped it running the model at all, so the split was never fairly
  compared. If detail shimmers in motion, that is the thing to look at again; it is in the history.

Streamline Present guides (2026-11-26): [restricted b1 contract](../../docs/dlssnr/design/present-depth-without-upscaler.md#approved-b1-implementation-contract), opt-in `PresentSlGuides=false`, D3D12 only; [host tests](../../tests/nr-sl-present-guides/README.md). Explicit identity and tracked recording are mandatory; HUD-less is unused. GPU/native qualification pending.

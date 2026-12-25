# Tests

Every suite is a self-contained directory with its own `run.py` and `README.md`.
The host suites are not a unit-test framework: many host runners compile production headers or source slices from
`OptiScaler/` and `retoque/` against local fakes under sanitizers; other suites
exercise Python readers, analysis and tooling directly. That is deliberate, and it is also the reason the suites
are honest about what they do not prove.

The generated [catalog](CATALOG.md) groups every registered suite by domain. `suites.toml` is the source of
truth for IDs, tiers and requirements; this README explains methodology and coverage limits.

## Running them

```bash
python3 tests/run_all.py            # the host tier, the default
python3 tests/run_all.py --list     # registry with tiers and availability
python3 tests/run_all.py --tier all # host and wine
python3 tests/run_all.py --list --group-by domain
python3 tests/run_all.py --domain nr,transport --strict
python3 tests/run_all.py --list --domain fg --format markdown
python3 tests/run_all.py --only nr-menu,nr-multipass -v
python3 tests/run_all.py --strict --report /tmp/retoque-results.json
python3 tests/<name>/run.py         # one suite; follow its README, tier and prerequisites
```

`run_all.py` never replaces a suite. It reads `suites.toml`, decides what can run
on this machine, runs the host tier in parallel and the wine tier serially, and
prints one summary. A missing toolchain is a skip with a reason, not a failure.

`suites.toml` keeps stable IDs plus explicit `path`, `domain` and `requires` fields.
Paths are relative to `tests/`; no suite directories have moved. Requirements distinguish
Python-only, C++ host and Wine-toolchain availability; individual GPU fixtures still
check their hardware/model prerequisites. `--only` continues to use stable IDs.

`--domain` accepts comma-separated registered domains and intersects the tier/`--only` selection;
`--skip` is the last filter. `--shard 1/3` takes the first of three disjoint host partitions after filtering.
Run all indices from 1 through the same total for complete coverage; a shard report is not release evidence.
The runner distributes longer timeouts first and never shards Wine suites.
Unknown/empty domain names are errors. Listing defaults to all tiers;
execution still defaults to host. Explicit `--tier` filters a listing, and `--only` still overrides tier.
`--list --format markdown --group-by domain` is deterministic and contains no machine-local availability claims.
Regenerate `CATALOG.md` after registry edits with `python3 tools/check_docs.py --write-catalog`.

`suites.toml` is also a drift guard. A directory with no registry entry, or a
registry entry with no directory, fails the run. Add a suite and you add its
entry, or the next run tells you.

## Results and interruption

Every execution writes an atomic aggregate JSON report to `<log-dir>/summary.json`, or the
path selected by `--report`. It records the run identity, git HEAD/dirty state, selected suites,
per-suite evidence and counts for PASS, FAIL, SKIP, TIMEOUT, ABORTED and INCONCLUSIVE.
A selection with skips, or no selected suites, is INCONCLUSIVE overall; `--strict` makes either
case fail the command. A suite that reports INCONCLUSIVE always causes a nonzero exit.

A suite may declare `result = "artifacts/result.json"` in `suites.toml` and use
`tests/_suite_result.py` to publish schema/version, current invocation ID and terminal status.
The FG input and provider fixtures use this contract. Exit zero with a SKIP stays SKIP;
missing, stale, malformed or RUNNING evidence fails. Exit failure always wins, with valid
current evidence retained for diagnosis. Legacy suites remain process-exit evidence;
that label does not imply every internal GPU scenario ran.

SIGINT/SIGTERM and suite timeouts stop the runner's child process groups, allowing four
seconds for fixture-owned cleanup, and persist terminal results. Fixtures own any children
that leave their process group. The standalone FG wrappers also record handled interruption.
An uncatchable SIGKILL or power loss can still leave a RUNNING file; it is never accepted as
terminal evidence by a later invocation. See [runner-results](runner-results/README.md).

## Tiers

| Tier | Needs | Suites |
|---|---|---|
| `host` | Python, `g++`, `clang++` | the `nr-*` suites, `deferred-release`, `vk-create-contract`, `vulkan-menu-lifecycle`, `bridge-lifetime`, `bridge-window`, `vulkan-query-readiness`, `mfg-pattern`, `mfg-patch-plan`, `mfg-probe`, `fg-synth-policy`, `sl-log-repeat`, `repo-privacy`, `deploy-safety`, `windows-installer`, `lsfg-shader-library`, `lsfg-integration`, `lsfg-presenter` and `lsfg-adaptive` |
| `wine` | msvc-wine prefix; `vulkan-overlay` and `vulkan-present-host` also need a graphical session, and they, `synth-motion-vk` and `guide-match-vk` a working Vulkan loader | `nr-gpu-timing-d3d12`, `nr-session-exit`, `synth-motion-d3d12`, `synth-motion-vk`, `guide-match-vk`, `vulkan-overlay`, `vulkan-present-host`, `dlssnr-loopback`, `nr-present-guide-identity-msvc`, `nr-hdr-d3d12`, `dx11-guides-transport`, `dx11-scene-transport`, `fg-inputs-d3d12` and `fg-provider-d3d12` |
| `wip` | registered, no runner yet | — |

The wine tier is serial on purpose. These suites compile through the single msvc-wine
prefix, which is also what `build-local.sh` uses, so do not start one while a
build is running. The build entry now takes the shared lock itself; call it directly.
The [maintenance guide](../docs/maintenance.md#build-and-toolchains) describes the stall signature,
retained evidence and manual-recovery boundary.

The `fork-compat` suite exercises NGX signature redirects and independent custom library paths;
`fg-locks` exercises the actual resize/release lock scopes when settings or the current FG change.
`fg-tag-extents` checks D3D12 tag origins and bounds; `fg-game-camera` checks validated camera
forwarding and its frame identity through delayed input, ring reuse and FG restart.
`fg-dlssg-options` checks common option caching, failed-write retries, generation invalidation, MFG restart and menu interlock, and that an `eWarnOutOfVRAM` result is noted for `[DlssNr] ReleaseWhenOff`, counts as applied and is polled until it ends.

For automated validation of those changes without a game, run
`python3 tests/fg-inputs-d3d12/run.py`. It combines both host suites with real DirectXMath camera
cases, 64 D3D12 GPU crop/readback checks and failing mutation controls. It is registered in the
wine tier. See [its README](fg-inputs-d3d12/README.md) for coverage and the SDK-consumer boundary.

For the complete serial rendering regression, run `tools/test-rendering.sh`. The full plan
checks inherited X11/XWayland connectivity, requires every host suite to PASS, builds Release,
then runs D3D12 input checks, moving NR, replay, five NR Vulkan cases and the real DLSS-G provider.
`--host-only` needs no display; `--no-build` uses the existing DLL pair. `--replay-quality` selects
the opt-in temporal corpus, while `--fg-steady-seconds 15` requests sustained FG counter
qualification. `--report` and `--log-dir` select retained evidence, including fresh replay
comparisons and heatmaps. Models/plugins must already be supplied locally. A non-PASS step
stops the sequence. See [the entrypoint documentation](../tools/README.md#test-renderingsh)
and the individual GPU suite READMEs for exact coverage and limits.

## What the suites cover

- `deferred-release` — the production deferred queue with a fake clock: drained/lost owner
  retirement, late enqueue refusal, handle reuse and a detached-collector race at Vulkan device teardown.
- `vulkan-menu-lifecycle` — the whole production `menu_overlay_vk.cpp` (plus the surface hook's menu block)
  against fake Vulkan, ImGui and Win32 with an ordered event log: a second window never drains or tears down
  the menu, same-window recreation hands over, a concurrent first attach from two threads ends with one owner,
  failing creates and drains stay consistent, a destroyed menu window re-binds with one backend shutdown, and
  non-menu presents pass through untouched, and a surface hook that lost the race with another window's first
  create leaves that menu alone. The hidden-splash policy is a recorded expectation. No GPU.

**Host tier.** `suites.toml` is authoritative; `--list` prints the current registry. The invariant/evidence/analysis/tooling suites run Python directly; most other suites compile
production headers or source slices with local fakes under AddressSanitizer and UndefinedBehaviorSanitizer.

- `build-lifecycle` — internal compiler-prefix locking, owned child supervision, workload progress and rollback of output publication using controlled native processes. No Wine or GPU.
- `runner-results` — structured status propagation, stale/invalid evidence, aggregate reports, timeout and interruption cleanup. No rendering runtime.
- `rendering-orchestration` — serial command planning, graphical preflight, bounded fresh replay artifacts, strict receipts and binary identity, temporal profile/plan contracts, Vulkan scale evidence, and terminal reports on failure/interruption. Native controls verify cleanup and unrelated-process survival. No Wine or GPU.
- `nr-vk-recording` — recording epochs, bounded slot leases, production dispatch/teardown and Vulkan lifecycle forwarding under sanitizers. No GPU.
- `nr-vk-meter` — actual meter allocation bodies with every construction stage and slot faulted, poisoned failed outputs, complete publication, cleanup and retry. No GPU.
- `nr-vk-meter-readback` — atomic retirement publication and actual feature helpers: delayed/discarded/resubmitted recordings, saturation, serial ordering, setting invalidation and abandonment. No GPU.
- `nr-vk-scaler` — the NR-owned scaler constructor, reservations and dispatch: immutable descriptor/constant slices, stale/foreign batches, admission before effects and allocation/bind failures. No GPU.
- `fg-qualification` — provider counter qualification, identity and duration protocol, including the actual portable C++ phase scheduler. Synthetic x2/x3/x4 records do not qualify hardware.

- `fg-provider-evidence` — the real DLSS-G provider evidence judge rejects incomplete records and missing interpolated presentation surplus. No GPU.

- `nr-moving-evidence` — independent moving-scene analyzer against known geometric motion, rejected zero/nonfinite guides, processing/repeatability checks and timing percentiles. No GPU.

- `nr-replay-format` — v1 capture/run schema, bounded raw/PFM readers, unsafe paths, hashes, clocks, completion and coverage rejection; explicit registry paths. No GPU.

- `nr-replay-metrics` — analytic motion/jitter, pulse/regions, temporal coverage, ghost/blur/golden mutations, A/A calibration, verdicts and stdlib PNG/report artifacts. See [offline replay](../docs/dlssnr/design/offline-replay.md). No production replay or GPU quality claim.

- `nr-ab-compare` — stdlib offline Stage 0/1 capture analysis: synthetic PNG/PFM/raw pairs, detail/noise/colour/temporal controls, provenance and invalid-input rejection. No GPU or image-quality claim.

- `lsfg-shader-library` — the LSFG runtime shader library (`retoque/lsfg/LsfgShaderLibrary.{h,cpp}`): DLL discovery (Windows Steam `libraryfolders.vdf`, registry, Wine/Proton `Z:` paths, `$HOME`, `$XDG_DATA_HOME`, override, `Lossless.dll` folder mapping), PE `RT_RCDATA` SPIR-V module extraction (99 modules), SPIR-V magic validation, Quality/Performance and FP32/FP16 resource ID resolution, real user DLL extraction when present, and content-hash-keyed DXIL cache storage/invalidation; plus `tools/lsfg-study/convert.py`'s Float16 detection (synthetic modules, and exactly ids 51..98 on the real DLL).
- `lsfg-integration` — LSFG 3.1 as FSR-FG's interpolator (study branch, `retoque/lsfg/`): the DXIL PSV0 reader
  the root signatures come from (synthetic containers, every truncation and byte corruption), the pass graph
  (34 + 66 dispatches, extents against `tools/lsfg-study/PIPELINE_V3_1.md`, pools, one writer per image,
  variants, flow scale), the cbuffer table, which frames LSFG refuses, the warm-up/reset schedule, the `[LSFG]`
  four-point round trip and the `FSRFG_Dx12.cpp` call sites as a set. With `LSFG_DXIL_DIR`, the user's own 99
  converted modules against the graph. No D3D12 is executed.
- `lsfg-presenter` — LSFG at x3 and x4 through the fork of FFX's swapchain (study branch,
  `retoque/lsfg/presenter/`, `tools/lsfg-study/MFG_PRESENTER.md`): the pacing arithmetic in `MfgPacing.h` (x2's
  present delta equal to FFX's formula, x3/x4 splits, output-set double buffering, a steady-state schedule, the
  10 s summary), and source guards: FSRFG's swapchain calls routed, our swapchain created only behind the latch,
  the router forwarding everything else to `FfxApiProxy` unchanged, no FFX interface on the fork, nothing freed
  before the drain, AMD's MIT notice on every copied file and the SDK's bytecode verbatim. No D3D12 is executed.
- `lsfg-adaptive` — the presenter's log-only adaptive multiplier shadow (phase 1, `retoque/lsfg/presenter/MfgAdaptive.h`,
  [design](../docs/dlssnr/design/lsfg-adaptive-shadow.md)): MAKO's refresh budget (63/100 fps at x2 on 120 Hz, 165 Hz
  non-divisors), the cadence estimator (8/32 ms trace, bursts, hitch against sustained drop, stalls), the 5% delivery
  rule, MAKO's 40→30 FPS rejection at 120, the adviser's choices; source guards that `setGeneratedFrames`, its callers
  and the pacing writer are unchanged and the shadow lives only on the presenter thread. No D3D12 or display runs.
- `nr-kernel-profile` — DLSS-NR NvAPI CUDA kernel classification by prefix (pre_block, swin_*, vit,
  etc.), FP8 variant identification, and per-window timing aggregation (mean and maximum).
- `nr-drs-override` — the production `NvAPI_DRS_GetSetting` hook sliced out of `NvApiHooks.cpp` with its fork headers,
  against a fake driver (`DlssNr_DrsOverride.h`, `docs/dlssnr/design/model-310-9-16.md`): with NR off the three NR
  settings reach the reader byte for byte as the driver wrote them and nothing is logged; with NR on the preset
  selection reads as off, both enable switches pass unchanged, each value is logged once and on change; failed reads,
  non-DWORD values and a null output are left alone; the SR/RR preset handling is the same either way. The ids are
  spelled out from NVIDIA's R615 header, not taken from production. Not which component reads the settings, or whether
  a real driver applies them.
- `nr-detail-measure` — the "Measure detail" CPU tile reduction and statistical aggregation (detail added,
  Laplacian raw, flicker beyond native, OkLab chroma/warmth, and shadow darkening/crush), delta comparisons
  and textual metric generation.
- `nr-session-guard` — the NR session guard (`DlssNr_SessionGuard.h`): what a marker left by the last session
  means, by how it ended (a normal quit leaves none; an exception or a device NR saw lost disables under 10 minutes;
  an exit code or no end seen disables under 2 minutes and warns up to 10, the second in a row disabling), who owns a
  marker (live second instance, reused pid, the probe's answers), unreadable, other-format and read-only cases, the
  end of the process (fixed buffer, bounded lock tries, nothing started after it), the exact menu and log texts, and
  source guards on the call sites, the exit hook, the at-exit code paths and the project entries. The Windows file
  I/O is not exercised; the hook is, by `nr-session-exit`.
- `nr-residual-limit` — the residual limit (`docs/dlssnr/design/residual-limit.md`): the composition's guard
  and limit sliced out of `dlssnr.hlsl` and compiled against HLSL's intrinsics, held against the guard alone (off
  is the guard to the bit; on bounds both ways in stops, only narrows, stays inside the guard, symmetric); the
  host's clamp; source guards on where the constant is read, set, logged and shown. No GPU, no shader compile.
- `nr-pulse-metric` — the pulse metric (`docs/dlssnr/design/pulse-metric.md`): the edit's light from the GPU's
  grid, consecutive frames paired into light steps by kind (model, carried, every frame) with holes, gaps,
  late and non-finite readbacks breaking the pair, two-second windows, reset, the menu's words, the log line and
  its rate, and a synthetic cadence's pulse. Source guards on the pass and the renderer: off builds and records
  nothing, one sample per present. No GPU, no shader.
- `nr-zero-motion` — zero-motion detection (`docs/dlssnr/design/zero-motion-detection.md`): the probe's grid read
  out, a sample's depth moved only past two pixels of its own slope (TAA jitter on a still camera is not motion),
  a pan and a walk called dead after two readings of an all-zero field and held until one non-zero sample, real,
  partial and NaN motion never dead, shape changes and old probes starting over, and the `ZeroGuideReset` rule.
  Source guards: constants equal the cbuffer, one grid and one sampling on both sides, optional bytecode, the probe
  recorded once in `Dispatch` on the game's readable guides before the resample, the rule applied where the frame's
  reset is read, never a CPU wait, parked and freed. No GPU, no shader compile.
- `nr-vk-zero-motion` — zero-motion detection on the Vulkan after-upscale route (`docs/dlssnr/design/zero-motion-detection.md`,
  "Vulkan"): the production route state (`DlssNr_VkMotionProbe.h`) with the real ring, registry and detector, the
  production pass against recording Vulkan fakes, and the route's probe functions extracted verbatim, under ASan/UBSan:
  the command stream, None/None/Dead then Alive, the sentinel over an old valid grid, recording order, saturation and
  staleness, Dead on one device then a stable failure on another with no policy reset, refusals, exclusive slots.
  Source guards on the shader's `VK_MODE` block, the push block, the V-06 order behind `ZeroGuideReset`, no CPU wait,
  the route's ends and the project; seventeen planted mutants. No GPU, no shader compile.
- `nr-scene-cut` — scene-cut detection, phase 1 (`docs/dlssnr/design/scene-cut-detection.md`): the pure rule in
  `DlssNr_SceneCut.h`, not yet called by the renderer. Synthetic 16x16 grids in the pulse pass's layout: static,
  pans, zoom, hard cuts (a 100-pair recall floor), flashes, an explosion, muzzle flashes, fades and a dissolve; the
  warm-up, cooldown, pairing, blank-frame and game-reset hysteresis; the reset request's reset, shadow, late and
  game-already answers. Source guards: stdlib only, reads the game's frame and never the pass's output. No GPU.
- `nr-exposure-scan` — the exposure scan's candidate lifetime and capacity (`docs/dlssnr/design/exposure-scan-capacity.md`): the production `DlssNr_ExposureScan.cpp` against fake D3D12
  objects that keep destroyed ones for checking and the production submission model. A full list with a late
  exposure, recreation before a feature release, an exposure kept across one, attribution by id after a list
  change and a late completion, integer and quiet candidates giving way, waiting overflow, failed, unanswered,
  device-removed and discarded recordings, a freed address reused, a placed resource whose heap the game frees,
  view candidates at the boundary, the inert paths, and OptiScaler's own creations skipped inside
  `ScopedInternalResourceCreation` on the creating thread only; source guards on the call sites and on the scopes
  at Retoque's own allocation sites (the NR pass, its scratch, the zero guides, the MFG presenter). No D3D12
  runtime or GPU.
- `nr-present-boundary` — the present pass under the game's own DLSS-G (`DlssNr_PresentBoundary.h`):
  `HookMethod=2` declines on the wrapped entry below DLSS-G, Auto stays upscaled for the session once it has seen
  it, `HookMethod=1` and OptiScaler's own frame generation are untouched; source guards that `RunPresentPass` and
  the upscaled route decide through it. Not whether `State` reflects the game's DLSS-G in a given title.
- `nr-present-sync` — what `[DlssNr] PresentSync=auto` means: the D3D12 present pass waits for its write-back
  only when frame generation could be involved (`DlssNr_PresentSync.h`), and not under FSR-FG's own swapchain at the
  frame generation hook, which orders the pass on the GPU itself, unless multi-pass recordings are admitted one at
  a time; mutants of each condition of that exception, and source guards on the hook, the FG object's queue, both
  swapchains' fences and the admission rule. The wait itself is not exercised.
- `nr-present-fence` — the D3D12 present lists when their fence cannot prove completion
  (`DlssNr_FenceProgress.h`): the verbatim list, submit, idle-wait and HDR-retire helpers of `DlssNr_Dx12.cpp`
  against fake D3D12 objects under ASan/UBSan, one scenario per process. A removed device (`UINT64_MAX`, a wait
  woken by the removal, a refused `Signal`) never resets an allocator or releases what the lists read, and is said
  once; a live device behaves as before; mutation controls and source guards. No D3D12 runtime or GPU.
- `nr-dx11-route` — a D3D11 game's DLSS with NR on (`docs/dlssnr/design/dx11-native-dlss-guides.md`, steps 1
  and 2): `dlss_12` chosen over native D3D11 DLSS when `Dx11Upscaler` is unset, an explicit key kept, native DLSS
  reported once in the log and shown in the NR panel while it runs (`DlssNr_Dx11Route.h`, and the production layer
  `DlssNr_Dx11Upscaler.h` against a Config stub); source guards on the two call sites in `NVNGX_DLSS_Dx11.cpp` and
  the panel. Since step 3, the route line at HookMethod 2 only while the native guides are not carried, and each
  evaluate handed to the transport. No D3D11 device, NGX or DLSS.
- `nr-dx11-native-guides` — step 3 of the same note, option (c): a native D3D11 DLSS evaluate's depth and motion
  carried through the bridge to the present pass (`DlssNr_Dx11Guides.h`): every gate and refusal in order, another
  view of the game left out, the slot rotation against a simulated GPU (no set written while a list reads it), the
  window and its line; source guards on the transport (`DlssNr_Dx11Guides.cpp`), its one call site, the capture core
  it shares with the D3D12 route, the present host's half and shutdown. No D3D11, D3D12 or GPU.
- `nr-present-guides` — selection and completion tracking for the present-time guide snapshot ring
  (`DlssNr_PresentGuideRing.h`), preventing cross-queue GPU waits and DLSS-G deadlocks.
- `nr-present-guide-identity` — step 1 of `docs/dlssnr/design/present-real-guides.md`: the identity decision
  (`DlssNr_PresentGuideIdentity.h`) rule by rule and in its first-failing order, rule 6 enforced and not, that it only
  ever narrows the ring's pick, the null swapchain stamp, ring scenarios (frame generation, a late copy, the wrapped
  entry's lag, portraits, a resize, a second swapchain), a long run that reads only what the rules accept and never
  overwrites a read in flight, the per-window record and its line and rate, the source-change reset, the status and
  the menu's guides line, and the renderer's glue sliced out and run against fakes. Source guards hold that the present
  pass and the bridge read only the decision's slot. No GPU.
- `bridge-lifetime` — production D3D11/D3D12 bridge waits, failed submission, resize,
  ownership and deferred release against scripted COM/Win32 fakes, and which FG input and output
  the bridge is built for. Also a refused presenter resize and its recovery, the D3D12 overlay's
  render-target release under the present-thread race that caused it, and what a flip-model presenter needs
  on native Windows (two buffers at least, its overlay let go on an NR-only bridge). Also a second swapchain taking the
  window over: the old wrapper's surrender, and its `Present`, resizes, fullscreen and release afterwards.
  No GPU coverage.
- `bridge-window` — the takeover's device-free header (`retoque/with_dx12/Dx11wDx12_Window.h`): live bridges
  by window, newest first, with a count at zero never revived and `acquire` run under the lock `Remove` takes.
  Also the presenter gate, against a race of calling threads, and the sequence: only on E_ACCESSDENIED, one
  release, one retry. No D3D11, D3D12 or DXGI.
- `vulkan-query-readiness` — production Vulkan GPU timer (`GpuTime_Vk`, which upstream put under
  every `Shader_Vk`, NR's included, in place of the deleted `UpscalerTime_Vk`): its three-pair ring,
  nonblocking readiness retry, no publication on error, single consumption. No frame-identity or GPU
  synchronization coverage.
- `vk-create-contract` — the production `vkCreateDevice` path, `hkvkCreateDevice` through the Vulkan spoofing's
  device create and feature state and the NR extension block, against a fake driver that deep-copies the exact
  request it receives. The game's request unchanged after and during the call, also from read-only pages, every
  pointer alive until the driver returns (ASan), two creates interleaved on two threads and one nested on the same
  thread receiving what each receives alone (mutation controls must fail), Anti-Lag per device, no capability the
  device lacks requested, over API 1.0-1.4, failing or incomplete extension enumeration, NR, skip scopes, extension
  spoofing and dxvk/vkd3d-proton's create. No Vulkan.
- `mfg-pattern` — the real MFG byte signatures and scanner matcher against synthetic
  buffers, both wrapper clamp shapes (`r8d`, and the `edx` one of Streamline 2.7.3 to 2.14), and the
  foreign-gate patterns that recognise another unlocker's rewrite. Runs no patcher and touches no DLL.
- `mfg-patch-plan` — the MFG unlock's write half (`retoque/framegen/dlssg/MfgPatchPlan.h`) over a fake
  module whose writes can be told to fail: a patch group commits whole or rolls back whole, a half-written
  site is restored, a wrong read-back rolls back, a site changed since planning writes nothing, and a failed
  restore is reported without stopping the others.
- `mfg-probe` — the step-0 MFG-below-Ada probe logic (`retoque/framegen/dlssg/MfgProbe.h`, std-only): the
  gate exits before the claim, foreign-loader check, census, facts or emit off `[Turing, Ada)` (Ada,
  Blackwell, an NVIDIA adapter whose architecture was never read, Volta, non-NVIDIA), counted through an
  injected environment that also carries the production glue's stateful steps, plus the production gate
  memo (`GateCache`); the fatbin/cubin census over synthetic containers (SASS sm_86, sm_89/sm_120-only,
  PTX-only, bare cubins, an ELF inside a container, truncated and 2^64-wrapping lengths); CUDA sm_86
  loadability; the exact text of the module and admission lines and each NGX skip reason; and foreign-loader
  detection. With Crimson Desert's `nvngx_dlssg.dll` present it censuses the real provider against the
  offline inventory (70 containers, frame 0/31, 39 sm_86 cubins), read in place and never copied; that case
  skips when the file is absent. Writes nothing and runs no patcher or DLL.
- `sl-log-repeat` — the Streamline log repeat filter against the real `setDynamicMFGParams` line
  on a fake clock: one line per 10 s with the folded count, new sites at once, a bounded table that
  fails open. Runs no Streamline and no callback.
- `repo-privacy` — every tracked file outside `external/` and `OptiScaler/include/` is free of home
  paths, LAN or tailnet addresses and tokens; each pattern is self-tested against a sample and a near
  miss. Pure Python. A line that must keep a match says `privacy: allow`.
- `deploy-safety` — `tools/deploy-to-game.sh` on fake game directories: refuses while a process maps a file
  there (a Python child mmapping a fake DLL stands in for the game), on a foreign or case-variant DLL and on a
  second OptiScaler proxy name; Keep-ReShade renames and sets `[Plugins] LoadReshade=true` by replacing lines,
  never adding a second; the receipt and its partial form after an injected failure; dry runs write nothing;
  `--uninstall` returns the directory to its snapshot before the deploy. Python and bash, no Wine.
- `windows-installer` — `tools/install-windows.ps1`, the same contract for Windows users, on fake game folders
  in a pinned PowerShell 7.4 container (streamed in with tar, since the docker context may be remote) or a local
  `pwsh`: the same refusals, Keep-ReShade, receipt, partial receipt, dry runs and uninstall; receipts written by
  `deploy-to-game.sh` uninstalled by it and the reverse, and both scripts writing the same receipt and files for
  the same folder; `nvngx_dlssnr.dll` never touched. The running-game checks run through Linux stand-ins (a
  process started from the folder, a `flock`-emulated exclusive handle). Static checks (ASCII, the `.cmd`'s CRLF,
  the packager's allow-list) run always; without docker or `pwsh` the cases print `SKIP` and the suite passes on
  those. Nothing here runs Windows, Windows PowerShell 5.1 or the `.cmd`.
- `nr-render-geometry` — the render size's fallback to the feature's creation (D3D12, D3D11 and Vulkan NGX
  inputs, bound to the evaluated handle), its retirement after DRS or malformed dimensions, poisoned margins, and
  display-resolution motion before the upscaler, from the production resolver, Dispatch's geometry block and
  GatherGuideFrame against fake NGX parameters. No GPU.
- `nr-untracked-retire` — the default (untracked) D3D12 NR retirement's present-queue fence gate
  (`DlssNr_UntrackedRetire.h`) and verbatim `ParkNr*` / `TickNrRetired` slices under ASan/UBSan: the 32-tick count
  gate plus `completedValue >= parkedSerial + 1`, `UINT64_MAX` and device-removed retention, `uint64_t` saturation,
  live-device count-only fallback logged once at `INFO`, unchanged shutdown countdown, and source guards on the four
  D3D12 `Present` sites. No GPU.
- `nr-geometry-metamorphic` — the NR input geometry under equivalent representations of one analytic scene (Codex
  N-03): render size through Width/Height, subrect or creation; guides at non-zero bases in padded allocations with
  sentinel margins; MV units with a compensating scale; MVLowRes against display vectors; BGRA colour. Pushed through
  the production GatherGuideFrame, Dispatch's geometry/reference/scale blocks, the Vulkan route's plan and the guide
  resample's own HLSL on a CPU shim. Exact relations bit for bit, lossy ones under a stated half-texel bound, an
  analytic check, D3D12 against Vulkan, motion bounded by its own allocation, and 15 mutants (margin reads, unit
  changes without the scale) that must fail. No GPU or model.
- `nr-replay-transform` — `tools/replay/transform.py`, the metamorphic replay captures: guides re-packed at a base
  in padded planes with sentinel margins, MV units with a compensating scale, MVLowRes at 1:1, colour as RGBA8, BGRA8
  or alternating with resets on swap frames, and the run comparison that reads each output in its own channel order.
  On a synthetic capture that `run_replay.load_capture` accepts. No GPU.
- `xefg-dynamic-target` — XeFG Dynamic MFG's target (`XeFG_DynamicTargetFps`, through the production
  `XeFG_DynamicMFG::TargetFps`) at or under the refresh rate when frame generation presents with V-Sync, at
  60/120/165 Hz and an unknown refresh rate; FGPresent's final sync interval as the V-Sync signal; both
  controllers settling on a simulated game whose generated frames over the refresh are dropped. No XeFG or DXGI.
- `fg-dlssg-backbuffer-index` — FGPresent's DLSS-G block, sliced from `hooks/FG_Hooks.cpp`: `GetCurrentBackBufferIndex`
  on the DLSS-G swapchain exactly once on every DLSS-G present (DLSS-G refuses a frame without it), whether the
  game's own Reflex markers are used or OptiScaler's, and ahead of OptiScaler's frame token; the token and
  `ePresentStart` keep their condition. 192 cases against Streamline and DXGI fakes; no DLSS-G.
- `display-only-adapter` — `retoque/misc/DisplayOnlyAdapter.h` against a fake D3DKMT, and IdentifyGpu's enumeration checked
  to call it: an indirect display that cannot render (Parsec's virtual display, named like the real GPU) is skipped
  instead of becoming the primary GPU; an adapter the kernel cannot describe is kept.
- `optiscaler-instance-claim` — `retoque/misc/InstanceClaim.h` and dllmain's attach block against a fake Win32: the
  first OptiScaler copy in a process claims it, a second proxy name in the same folder runs in pass-through instead
  of hooking twice, and the first copy reports it after the GPU list. Child and excluded processes are unaffected.
- `dlss-library-path` — dllmain's `[Libraries] NvngxDlssPath` block, sliced and run on real folders: a folder with
  or without a trailing separator, or the file itself, keeps the file's path, so NGX's feature paths get the folder
  (they took its parent before); a folder without the file or a missing path leaves the search to run.
- `fg-streamline-real-object` — `Util::CheckForRealObject` and the three DLSS-G factory sites that call it
  (`DLSSG_Dx12.cpp`'s two swapchain creations, `DxgiFactoryHooks::HookToDLSSGFactory`), sliced and compiled
  against a Streamline-shaped factory proxy: the real factory's count is unchanged after eight swapchains, and no
  caller anywhere releases the borrowed object it got back. No Streamline or DXGI.
- `fg-fullscreen-hooks` — the FG swapchain's fullscreen hooks, sliced from `hooks/FG_Hooks.cpp` and compiled
  against fakes that follow DXGI's contract: `GetFullscreenState`'s two optional arguments reach the original as
  given and only the ones passed are rewritten, a reported fullscreen comes with the window's output (AddRef'd,
  never replacing or leaking one the chain returned), and `GetFullscreenDesc` writes nothing through NULL;
  `[XeFG] ForceBorderless` left on with FSR-FG, DLSS-G or Reprojection changes nothing in `SetFullscreenState`,
  `ResizeTarget` or the resize's window cover (an exclusive chain leaves exclusive, the D3D11 bridge's presenter
  take-back gets through), while XeFG with the key still emulates. No DXGI.
- `fg-synth-policy` — synthesized FG's decisions (fast-motion response on incoherent motion
  and its cap, low-fps floor, duplicate-present advice, which HUD fix runs for which output), the
  motion statistics they are made from, and the NR/FG motion handoff, from the production headers,
  plus a guard holding the HUD mask's thresholds equal to DLSS-NR's. Pure logic on rows laid out as
  the readback lays them out: no GPU, no FSR, no DLSS-G. Also the UI layer's own mask on the CPU, the shader's
  header over fixtures: a glyph and a 1 px frame over a pan are taken whole, and a swaying silhouette, a moving
  patch, rain and a straight edge along a pan are not.
- `nr-before-upscale` — pre-upscale boundary functions against strict host fakes.
- `nr-capture` — the comparison capture's pure half (`docs/dlssnr/design/comparison-capture.md`): the PNG writer
  (stored deflate, CRC-32, Adler-32, the provenance tEXt chunk) and PFM, decoded with Python's `zlib` and checked
  pixel by pixel against readback-shaped sources with padding, every half and R11G11B10 value, the
  request/record/ticket/hand-off state machine over a fake backend (nothing read before completion, nothing freed
  before it is proven safe), the menu button's table and its order, the record site's refusal order, names and the
  64-pair cap applied after the write, write-then-rename with the failing step named, the folder in a real read-only
  directory, the record's exact text from the production builders and in its three forms with the repository's
  privacy patterns run over it, and source guards on the pass. No GPU.
- `nr-cadence` — model cadence (`docs/dlssnr/design/model-cadence.md`): the production scheduler (age
  in presents the pass ran at, the held reset, forced model frames, every refusal with its reason, off
  allocating nothing) and the production per-pixel rules -- the header the shader includes -- over
  synthetic sequences: a still scene carried exactly, integer and sub-pixel pans, an occluder
  restarting the chain, no match no fill, UI protection. Smoothing (`docs/dlssnr/design/cadence-smoothing.md`):
  the walk's weights and per-frame decisions, weight 0 equal to the carry to the bit, a drift arriving in equal
  steps and moved with the surface, disocclusions and the interface taking the answer at once, the light
  limiter's rule, space and rate. The first-carry coarse-history orchestration
  (`docs/dlssnr/design/cadence-deferred-coarse.md`) against legacy pixel/reference controls. Source guards on the
  pass. No GPU, no shader.
- `nr-dispatch` — composition constants, descriptor slots and partial initialization cleanup.
- `nr-enlarge` — Transfer 2, the model's edit enlarged by a private DLSS Super Resolution: the
  decision table (what the resolve is sent and why, supersampling and Vulkan included), the carrier
  through FP16, the NGX adapter's parameters and release order against a recording core, and
  production's plan, build, evaluate, retirement and Retry, sliced out of the renderer and run against
  D3D12 fakes that chain every barrier. No GPU, NGX or shader.
- `nr-gpu-timing` — portable timing validation, plus the duplicate-execution
  guard at the submission boundary, and the HDR present conversion's own sample (its decode and encode,
  outside the Dispatch interval). Also independent Present/guide-capture GPU regions, the four-stamp Present
  split and the separate Present CPU stream under host fakes; these do not prove native D3D12 behavior.
- `nr-gpu-timing-config` — the Config GPU-timing transactions and their INI
  expressions.
- `nr-present-depth` — log-only D3D12 depth ranking, refusals, lifetime generations, bounded recordings, atomic
  descriptor lookup and log windows, plus hook/config source guards. Optional full adapter syntax check against
  MinGW D3D12 headers; no Detours runtime, GPU, game or DLL build.
- `nr-mask-inspection` — log-only `MaskInspection=log`: off measured inert (allocations counted, clock unread,
  observer untouched), the key through the production read/save statements and the shipped INI, what a line states,
  its two-second rate and 256-line budget, generations, and the statements added to `Dispatch` compiled and run as
  written against the production frame/constants/pass structs; each rule broken by a seeded mutant. No D3D12, shader, DLL build or game.
- `nr-invariants` — the `DEVELOPMENT.md` §4 guards against the live tree: config
  round-trip for every `DlssNr` key, struct equals cbuffer, precompiled headers equal
  the committed bytecode, retired identifiers. Pure Python, no compiler.
- `nr-native-rules` — native D3D12/Vulkan rules over the fork's passes, read off the source and the
  committed bytecode: every DXIL binding (PSV0, decoded from the header the build embeds) inside the
  root signature its pass creates, root-signature cost, root-constant and table writes against their
  parameter, upload/readback heaps in their fixed state, no same-state transition, CBVs at their
  buffer's own address (the aggregate form too), SPIR-V push-constant blocks within 128 bytes and
  format-less storage images only where the feature is checked, typed UAV loads beyond R32 only behind
  a format-support check, every zero-guide clear settled both ways, and no byte array cast to `pCode`.
  Each check fails on a seeded violation. Pure Python; the audit it came from is
  `docs/dlssnr/design/native-api-rules.md`.
- `nr-localization` — the real portable `.lang` parser and the repository ImGui
  hash; label identities and collisions under translation, and a drift guard that every
  menu string routed through the translator has a pt-BR entry. Every shipped pack (pt-BR and the eight
  drafts) loads, has exactly pt-BR's keys and keeps printf directives in order; Latin and Cyrillic packs
  use only glyphs of the embedded Hack font; the menu CJK font decision (`retoque/misc/MenuFonts.h`) picks
  the right script and covers every other character. Slowest suite, around a minute.
- `nr-format-swap` — the production format-change lifetime code against fake resources: an RGBA8/BGRA8 swap
  (27/90, 28/87, 29/91) keeps the model's history and the calibration; a size or transfer change with it, every
  other format change and a game Reset still reset. Text guards on the settling gates and the cadence signature.
- `nr-log-rate` — the log rate limiter against injected time points, a recorded
  session replay, and the four real report classifications/initializers extracted
  from the renderer, including manual configuration changes and reversals.
- `nr-menu` — pass-menu control flow driven by scripted ImGui events.
- `nr-game-profiles` — the keys some games need before NR runs in them (`DlssNr_GameProfiles.h`): exe match, table
  integrity, the apply rules against a fake option (the user's ini wins, values go in volatile), Proton's
  nvapi64.dll found through `WINEDLLPATH`, and the wiring (gated on NR and `GameProfiles`, one call after upstream's
  `ApplyGameConfigs`, four config points).
- `nr-model-loader` — what the model loaders decide from bytes: the model's caller-path import
  slots (for `ModelLoader=direct`) and the NGX loader's feature-18 table (the 616.64 route), against
  synthetic PE64 images and, when present, this machine's real `_nvngx.dll` and model; the 616.64
  faulting-pairing predicate; and the direct runtime held to the forwarder's writes. Runs no model.
- `nr-model-file` — `[DlssNr] ModelFile`: the startup selection rule, auto preservation, named refusal, labels
  and source wiring; backend loading remains a runtime boundary.
- `nr-multipass` — portable multi-pass chain helpers.
- `nr-vk-passes` — first safe slice of Vulkan chain decisions: creation evidence, refusal, budget,
  settings failure and shared routing/settling, with eight mutants. Runtime remains one/master;
  no Vulkan or GPU execution.
- `nr-pass-config` — the pass-settings codec and the four-point Config round trip
  for the master keys.
- `nr-config-locale` — locale-independent float serialization (`GetFloatValue`, `SerializeAnchors`),
  single-comma decimal recovery (`isFloat`, `PassConfig::Float`, `LoadAnchors`, `PackOverlayValue`),
  and dot-decimal NR log lines (`PresentCpu::Format`, `ReportScalingRatios`) sliced from production
  sources and run under a live comma `LC_NUMERIC` and ASan/UBSan, plus source guards. No GPU.
- `nr-periphery` — peripheral compression's layout and per-pixel mapping, compiled from the header the
  shader includes: extents and stated refusals, the inverse, monotonicity and no kink at either join,
  the whole-texel centre at 100, the uniform path it must reduce to (the guide read and the downsample),
  the colour pack's weights and conservation, and motion converted in frame pixels (the defect in
  wilsjo2's v0.8.91 pinned). Also holds its constant block to the cbuffer. No GPU, no model.
- `nr-present-host` — what the production present host builds and when: a frame too small
  for the model, a resize, the pass switched off, an HDR swapchain declined, and on which list the
  model is created. With `[DlssNr] HdrPresent`, the HDR decision table, the D3D12 route's per-window
  colour record and the bridge's decode and encode around the pass, every resource state tracked.
- `nr-hdr-math` — the HDR present conversion (`docs/dlssnr/design/hdr-present-conversion.md`): the
  shader's own maths sliced out of `dlssnr_present_hdr.hlsl` and held to a float64 reference -- every PQ
  code round-trips, untouched HDR10 and scRGB texels come back bit for bit through FP16 and the
  composition's white point, an edit lands within one code -- its constants and matrices against the
  BT.709/BT.2020 primaries, and source guards on the pass class and both hosts. No GPU, no shader.
- `nr-uimask-rule` — the HUD-protection mask's per-pixel rule, compiled from the header the shader
  itself includes, over synthetic sequences: a glyph over a panning scene is protected after the
  streak and nothing else is; still, grainy scenery beside a swaying silhouette is never protected
  (the rim the first slice left in PCSX2); a vanished glyph loses its protection at once.
- `nr-shutdown` — the private NGX core shutdown adapter and its public calling contract.
- `nr-sl-tag-inventory` — the Streamline tag inventory: declaration accumulation, lifecycles, packing/snapshot
  and hook wiring; it does not establish game-buffer content or Present readability.
- `nr-submission` — the command-list submission lifetime model that gates
  resource release.
- `nr-timing-boundary` — timing metadata and UI boundary, and where the timing
  markers sit. Also the Present split placement/labels and its separation from CPU waits.
- `nr-vk-extensions` — the Vulkan device-extension merge the NR hook hands `vkCreateDevice`,
  compiled against the real Vulkan headers: `VK_KHR_` and `VK_EXT_buffer_device_address` never
  leave it together, and the one the game asked for is the one kept.
- `nr-vk-guides` — the Vulkan after-upscale route's guides below the frame's size
  (`docs/dlssnr/design/reduced-scale-guides-vk.md`). `DlssNr_GuideMatch.h`'s plan (matched, the game's regions, or the
  frame refused rather than handed frame-size guides) is held against the D3D12 route's arithmetic, and
  `DlssNr_GuideMatch_Vk.h`'s rules for the game's views, the outputs, the push block and dispatch, compiled against the
  real Vulkan headers. Source guards cover the route: decided before any recording, the evaluate handed the plan, freed
  after a drain, abandoned with a lost device. No Vulkan device.
- `nr-vk-present-host` — the Vulkan present host's stages 1 to 5 (`docs/dlssnr/design/nr-vulkan-present-host.md`):
  the registry header (`DlssNr_VkPresentRegistry.h`) through its state machine -- records with ids of their own, a
  reused handle as a new record, two devices with the same swapchain handle value, destroys taking their children,
  unknown and internal objects, the window, creation and destruction lines field for field -- and the transport's
  decisions (`DlssNr_VkPresentTransport.h`): the usage plan at swapchain creation and every refusal's reason, the
  route at present (same queue, cross-family, concurrent, none), the ring, the counters. Source guards: one call site,
  first in `VulkanHooks::Hook` and ahead of the marker check, gated before anything else; only an eligible swapchain's
  usage and a transported present's waits ever edited; no refusal after a wait is spent; locks in order; drains
  before frees. Stage 3: the colour plan, the device's extensions and bufferDeviceAddress, the model's counters and
  lines, the one-owner arbiter; guards that a model frame is decided before recording, counted on submit, seen
  complete on a fence, freed only idle and abandoned on a lost device. Stage 4 (`DlssNr_VkPresentFg.h`): the
  frame-generation shape from the state the D3D12 route reads and the FG output's own facts, the carry decided for
  each (untouched, or the round trip without NR in the pacer experiment), the unsupported line's text, Streamline's
  log lines sorted into fence timeouts, pacer lines, warnings and errors, and the pacer trace's windows, percentiles
  and flushes; guards that the frame-generation branch comes before housekeeping and before any edit, that the trace
  is off unless its key is on, that its locks are leaves, and the Streamline call sites. No Vulkan or Wine.
- `nr-zero-guides` — zero depth and motion for a host with no engine buffers, and the
  two-heap clear contract.

**Wine tier.**

- `fg-provider-d3d12` — synthetic D3D12 game through the full production DLL and the
  installed real Streamline/DLSS-G plugin. The runtime oracle must observe actual
  interpolated presentation surplus, rather than counting application presents alone.
  See [its README](fg-provider-d3d12/README.md) for supported phases and prerequisites.

- `dx11-guides-transport` — the native D3D11 guide transport's API sequence (`dx11-native-dlss-guides.md`, step 3)
  on real devices under a local Proton, DXVK and vkd3d-proton as a game gets them: depth and motion formats cross
  through shared textures and a shared fence into ring-style clones, six frames each, read back byte for byte. It
  also takes apart the hazard the transport is built around: D3D12 never sees a D3D11 copy into a shared texture that
  keeps the depth-stencil bind, unless D3D11 accesses it again before the hand-off. No OptiScaler, NGX or game; SKIP
  without a local Proton.
- `nr-session-exit` — the session guard's exit hook (`DlssNr_ProcessEnd.cpp`, built as shipped) in a real process
  under the system Wine and the newest GE-Proton's: every way a process ends itself reaches the hook once, with the
  status the design note predicts and the other threads still running; a process killed from outside, and
  `abort()`'s fail-fast, record nothing. Never loads OptiScaler.dll, NGX or a game.
- `nr-gpu-timing-d3d12` — real D3D12 timestamp queries in an isolated prefix. It
  never loads NGX and never launches a game.
- `nr-present-guide-identity-msvc` — `nr-present-guide-identity`'s decision cases and its glue slice, compiled by
  MSVC in a private copy of the prefix and run under Wine: the same checks through the compiler and standard library
  the DLL ships with. No D3D12.
- `dlssnr-loopback` — drives the production NGX exports, NR composition, resolution changes
  and shutdown on a real GPU under Proton.
- `synth-motion-d3d12` — the synthesized-motion estimator on a real D3D12 device: endpoint
  error against known motion, the axis signs, scene cuts, abandon semantics and GPU time; and
  synthesized FG's HUD mask on the same frames (no scenery marked, precision and recall on the
  overlay, its depth and UI layer exact).
  `--source nvofa` runs the NVIDIA Optical Flow source through the same sequences, and skips
  when `nvofapi64.dll` or its shaders are unavailable. No NGX, no game.
- `synth-motion-vk` — the same estimator on Vulkan (`SynthMotion_Vk`, its SPIR-V from the same sources) on a real
  device under Wine, with core and synchronization validation on (each proved active) and zero errors required: the
  D3D12 suite's frames, sequences and scores (`synth-motion-d3d12/sequences.h`), judged by its `judge()`, a pan and the
  cut also three frames in flight, and GPU time. SKIP when the device cannot run it. No NGX, no game.
- `guide-match-vk` — the Vulkan guide resample (`DlssNr_GuideMatch_Vk`, its SPIR-V from the D3D12 pass's HLSL under
  `VK_MODE`) on a real device under Wine, with core and synchronization validation on (each proved active) and zero
  errors required. Analytic depth and motion in the game's formats are read in `SHADER_READ_ONLY_OPTIMAL` with subrect
  bases: DOOM Eternal's 2293x960 under a 1720x720 model and four other shapes, one 20 frames deep with three in flight.
  Every texel must be bit-exact to `PointSource`. SKIP when the device cannot hold the outputs. No NGX, no game.
- `vulkan-overlay` — builds a real DLL and drives real Vulkan to exercise overlay
  lifetime.
- `vulkan-present-host` — the production DLL from `build-local.sh`, uninstrumented, under a Win32 Vulkan application,
  with core and synchronization validation on (proved active) and zero errors required: with `[DlssNr]
  VulkanPresentHost` on (under the marker, under `SkipHooks`, beside the bundle with its menu off and on) every line
  of the host is held against the application's own record -- which presents the round trip carried, by the same
  queue or across families from a compute-only presenter, with zero, one and two waits, and which it refused when
  more were in flight than its ring holds; usages edited at creation; retirements at recreation, resize and device
  destruction -- and every presented image read back equals the pattern the application made. A surface that hides
  TRANSFER_SRC (a native test layer) keeps every swapchain observe-only. With the key or the master off there is no
  host line, and under the marker vulkan-1.dll's exports are byte-identical to before OptiScaler loaded. Plus a D3D11
  and a D3D12 title through a local Proton's DXVK (validated) and vkd3d-proton: their swapchains get TRANSFER_SRC and
  every present is carried (SKIP without a local Proton). Stage 3 (`nr*` cases, `nr.cpp`), under Proton with the real
  model from the local kit and the driver's NGX core: cold NR on every SDR present (BGRA8 UNORM and sRGB,
  cross-family, an extent not a multiple of eight, working scale 0.5) -- every read-back exact with `ApplyModel` off,
  changed by about three eight-bit steps with it on -- and refused, with every read-back exact, for a device without
  `VK_NVX_binary_import` (the test layer hides it), the kit's old forwarder, and no model (SKIP without the kit or a
  local Proton). Stage 5 (`nr-synth-motion`, `[DlssNr] SynthMotion`): the picture panning, the estimator made with every
  product off the present path and its field the model's motion guide after each swapchain's warm-up, validation
  clean, at native and at half the working size (the field at the model's working size); `nr-pan-zero` is the same pan
  on zero motion, and both report how much of the unmoved previous frame the
  model's edit carries. Stage 4: `nr-trace` holds the pacer trace's counts to the application's, and `nr-fg-vk`
  (`-transport`) runs OptiScaler's Vulkan FSR-FG output with no DLSS-G input: every present set aside as frame
  generation (or carried without NR in the experiment arm), never the model, validation reports only FSR-FG's own. No
  game, no Streamline and no generated frame.

**Not a suite.** `nr-before-upscale/verify-invariants.py` is a one-shot evidence
script pinned to baseline commit `660303ec`. `run.py` does not call it and
`run_all.py` does not run it. Invoke it by hand when you want that comparison. It
asserts the shader is unchanged since that baseline, so it fails after any shader
edit by design; `nr-invariants` carries its general checks against the live tree.

## What none of this covers

The host `nr-*` suites exercise decision logic against fakes. They do not execute NGX,
a real D3D12 device, or a real shader. A green run says nothing about GPU
behaviour, image quality, or performance. In-game validation is still required;
`CLAUDE.md` has the test target. For Neural Rendering changes, work through the
per-change-type review in `docs/dlssnr/design/DEVELOPMENT.md` §3 before
calling a change done.

## Adding a suite

1. Create `tests/<name>/` with `run.py` and `README.md`.
2. Register it in `suites.toml` with a tier, a timeout and a one-line summary.
3. `run.py` must exit non-zero on failure and take no required arguments.
4. Build into a `tempfile.TemporaryDirectory`, or into `tests/<name>/artifacts/`
   if you want the intermediates to survive for inspection. The root
   `.gitignore` already ignores `artifacts/` and `__pycache__/` everywhere; a
   per-suite `.gitignore` for those is redundant.
5. Prefer `g++`, `-std=c++20`, `-fsanitize=address,undefined`, `-Wall -Wextra
   -Werror`. Three host suites predate that
   convention and omit `-Werror`: `nr-before-upscale`, `nr-localization`, `nr-menu`.

### On the `stubs/` directories

`nr-gpu-timing`, `nr-gpu-timing-d3d12` and `nr-localization` each carry their own
`stubs/Logger.h` and `stubs/pch.h`, and no two are the same file. That is not an
oversight to consolidate: each stub is the minimum that suite's translation unit
needs, and shrinking a stub is how a suite proves it does not depend on more.
Write a new minimal stub for a new suite rather than reaching for a shared one.

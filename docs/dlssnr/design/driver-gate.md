# NR minimum NVIDIA driver gate

Status (2026-12-20): implemented, host-tested and built with MSVC under Wine at `6feafaf3`.
**No native Windows or GPU qualification of this change.** See [hardware support](../../hardware-support.md)
for the separate render-device check.

## Evidence

DLSS Unlocked issue #60: an RTX 2080 Ti on Windows driver 576.88. NGX refused feature 18 with `FAIL_OutOfDate`
("please update display driver"), a loader that calls the model itself then created it anyway, and the GPU hung until
a reboot. ShyVortex/OptiScaler-DLSSNR-PreSR-Multipass answered it in `97f35314` (version gate), `521138df` (menu and
hotkey) and `dec66857` (no direct-runtime fallback after `FAIL_OutOfDate`), GPL-3.0. 610.88 is the oldest driver that
fork verified running NR; 616.64 is the first with official support ([ngx-driver-616.md](ngx-driver-616.md)).

## Why Retoque's shape differs

In that fork the proxy asks the driver's NGX for feature 18 first and falls back to the direct runtime on failure, so
"do not fall back after `FAIL_OutOfDate`" is one branch. Retoque has no automatic fallback (`DlssNr_Dx12.cpp`: "Nothing
falls back automatically"), and its two loaders, the forwarder and `ModelLoader=direct`, call the model's own
`Init_Ext`/`CreateFeature` without asking the driver at all. The risk here is therefore the version itself, plus the
user switching route (UseProxy off, ModelLoader, Retry) after any NGX call said `FAIL_OutOfDate`. Hence two refusals,
both in `retoque/dlssnr/DlssNr_DriverGate.h`:

1. **Version.** `ApplyDriverGate` (`DlssNr_Session.cpp`), called from the GPU worker (`getGpuInfo`, dllmain) after
   detection. `NvAPI_SYS_GetDriverAndBranchVersion` reports the system driver. Take a successful NVIDIA read
   from the adapter list even when another vendor drives the display. NVIDIA, native Windows, known
   version below 61088: the block is published and `DlssNrEnabled.set_volatile_value(false)`. The ini is never
   written (`value_for_config` returns the user's value while volatile) and `Config::Reload` keeps it (it only fills
   unset values). Logged once as a warning; a supported, unknown or Wine version is logged as information.
2. **Latch.** NGX `FAIL_OutOfDate` (`0xBAD0000C`) at the guarded setup calls sets a process-wide latch: the
   direct runtime's `Init_Ext` and create, the forwarder's results read back after a failed build, and the proxy's
   `CreateFeature(18)`. The Vulkan before/after-upscale routes and present builder also check failed init and
   create results. The optional D3D11 probe checks requirements and init; its forwarder stops trying entry points
   on that result. A direct-runtime create that answers `FAIL_OutOfDate` with a handle returns `nullptr`; the
   handle is abandoned, never evaluated or released.

## Not gated

- **Wine/Proton.** dxvk-nvapi reports Linux driver numbers, which do not compare with Windows'. Gating on the NGX
  loader's build instead (`DlssNr_NgxInfo::DriverFromLoaderVersion`) was considered and not done: on 2026-09-28 Linux
  615.71.09 shipped wine loader 32.0.16.1691, which that function reads as "616.91", and nothing establishes that the
  wine loader's Windows-style number tracks the feature support the 610.88 threshold stands for. Not clearly safe, so
  exempt. The latch still applies under Proton.
- **Unknown version** (NVAPI absent, failing, or fakenvapi): not blocked; the latch still applies.
- **No NVIDIA adapter detected**: no system driver verdict to publish. A non-NVIDIA renderer is refused
  separately at NR entry, including on a system with an eligible NVIDIA GPU.

## Off path, resources, reset

The worker reads the detected inventory once, independent of the NR toggle. There is no per-frame NR adapter
check when NR is off. The gate owns no GPU or OS resources. A driver update needs a game restart, which is
also when the version is read again. A failed adapter match is not a driver latch.

## Menu and controls (DEVELOPMENT.md section 2.5)

While version-blocked: an amber line above "Enable Neural Rendering" names the minimum, the recommendation and the
detected version and says the settings are unchanged; the checkbox is shown disabled; the session guard's "Enable
anyway" and the "Off. The model stays loaded" line are hidden; `SessionGuardEnableAnyway` refuses; the NR hotkey is
consumed and shows the same message as a warning toast. While latched (any platform): the status line reads "Off for
this session: <reason>" and "Retry" is hidden, since a retry would be refused the same way.

## Known gaps

- An older forwarder without `dlssnr_vk_last_create` cannot report why Vulkan creation failed. The route
  still refuses the failed build. Use the matching DLL pair.
- Adapter resolution checks the detected driver before the worker publishes its verdict. A missing version
  is still unknown. Admission rechecks the process gate even on a cache hit; the Vulkan present worker also
  checks before starting a queued build. This is not cancellation of an in-flight driver call.
- `DlssNrEnabled` is written from the worker thread like upstream's other startup `set_volatile_value` calls; the
  create sites read the atomic gate, not the setting.

## Acceptance evidence

Host: `python3 tests/run_all.py --only nr-driver-gate,nr-model-loader,nr-dx11-route --jobs 3 --strict`.
The decision header and adapter resolver use synthetic inventory; the probe uses fake COM and model responses.
On native Windows, verify a recent driver logs "meets Neural Rendering's minimum", then check actual work.
Test the refusal UI with a simulated old version: the checkbox is disabled, the hotkey refuses, and a save
keeps the original setting. Do not attempt to run the model on a known-unsafe driver.

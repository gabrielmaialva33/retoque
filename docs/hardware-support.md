# Choosing a GPU and checking Neural Rendering

**Neural Rendering (NR) is optional and off by default.** It needs an NVIDIA RTX render adapter,
a compatible driver and a model you supply. Other OptiScaler features do not require NR.
An upscaler input, the name the game sees, a file found by setup or a frame-generation setting
does not establish any of those requirements.

## Where to start

These are source defaults and starting points, not a list of tested cards. Start with a working
game and upscaler, one pass, and frame generation off. Change one thing at a time. Check the
[evidence by hardware and platform](capabilities.md#hardware-and-platforms) before comparing results.

| Render hardware | NR with a compatible model | First check |
|---|---|---|
| GeForce RTX 20 (Turing) | Candidate, `auto` 0.50 | Check frame time at half size before adding any other pass. Not the GTX 16 route. |
| GeForce RTX 30 (Ampere) | Candidate, `auto` 0.50 | Verify the render GPU on hybrid desktops. An external FG loader can misreport the architecture. |
| GeForce RTX 40 (Ada) | Candidate, `auto` 1.00 | Lower `WorkingScale` if GPU time or memory is tight. The original 310.9.16 model is not for Ada. |
| GeForce RTX 50 (Blackwell) | Candidate, `auto` 1.00 | Still check the driver, model and route. This is not an automatic pass or a frame-rate guarantee. |
| GeForce GTX 16 | No | Leave NR off. OptiScaler can expose a DLSS input for translation; that does not make the GPU RTX. Try an available FSR or XeSS backend. |
| AMD RDNA 2 | No | Start with the game's upscaler or FSR 2/3. A detected INT8-2 model is not a guarantee of FSR 4 on that API. |
| AMD RDNA 3 | No | Keep FSR detection on auto. An INT8 path and an FP8-capable runtime are different things. |
| AMD RDNA 4 | No | FSR 4 FP8 is a candidate where the driver and backend expose it. Check the loaded backend before attributing results to FSR 4. |
| Intel Arc | No | Use the game's upscaler, XeSS or FSR where available. XeSS upscaling and XeFG are separate choices. |
| Steam Deck internal AMD GPU | No | Use the game's existing scaling or a compatible FSR path under Proton. Do not add an NR model or force an RTX identity. |

For RTX, **the original NVIDIA 310.9.16 model requires Blackwell**. RTX 20/30/40 need a compatible
build for the actual API; switching presets does not change the hardware requirement. See the
[model notes](dlssnr/design/model-310-9-16.md). `ModelFile=auto` looks for `nvngx_dlssnr.dll` beside
the proxy or game. A named file must exist; restart after changing it. The default loader and Vulkan
also need the matching Retoque forwarder `nvngx.dll_dlssnr.dll`. The forwarder is not the model.

## What auto decides

- `[DlssNr] WorkingScale` scales the model input, **not** game resolution. Half the width and height
  means one quarter of the input pixels, not one quarter of the frame time. `RRWorkingScale` is
  independent on the D3D12 ray-reconstruction route, which is off unless `ApplyAfterRR=true`.
  Each explicit scale overrides only its own automatic value, subject to route limits. Neither
  enables an unsupported adapter. See [timing examples](dlssnr/design/model-cost-across-architectures.md).
- The default D3D12 placement is after the upscaler (`Stage=0`, `HookMethod=1`). When the D3D11
  default would be native DLSS, NR can choose `dlss_12` on an eligible device. An explicit
  `Dx11Upscaler` wins. The optional D3D11 requirements probe checks the game's adapter; even a
  successful init does not establish feature creation or evaluation. If it logs
  `nvngx.dll_dlssnr.dll is missing dlssnr_d3d11_requirements`, use the forwarder from the same
  Retoque build. The probe skips init rather than assuming support.
- **Upscaler selection is separate.** For ordinary NGX super-resolution input, the
  [D3D12 selector](../OptiScaler/inputs/NVNGX_DLSS_Dx12.cpp) tries FFX for detected FSR 4 support,
  otherwise DLSS if eligible and initialized, otherwise XeSS. [D3D11](../OptiScaler/inputs/NVNGX_DLSS_Dx11.cpp)
  and [Vulkan](../OptiScaler/inputs/NVNGX_DLSS_Vk.cpp) start from FSR 2.2 and can select DLSS.
  These upstream selectors still use primary-GPU hints. Profiles, explicit choices, missing libraries
  and provider fallbacks can change the result. Check `Creating new` and subsequent fallback lines.
  `Upscaler support - fsr4: ..., dlss: ...` reports detection, not a successful feature build.
- The NR gate does not qualify or unlock frame generation. Keep experimental FG settings off while
  diagnosing NR. A higher requested multiplier is not proof of more real or presented frames.

## Which adapter and driver?

The in-game D3D paths match the game's device by adapter LUID, not display order. On Wine/Proton,
DXVK and vkd3d-proton can give the same GPU different LUIDs. If a **nonzero** LUID has no match,
NR can check the only hardware adapter when it is NVIDIA. An exact match always wins, including a
software adapter (refused). An unmatched LUID on native Windows, any zero LUID or an ambiguous
inventory stays unverified. One NVIDIA alongside an Intel or AMD GPU is **not** a single-GPU system.

Vulkan reads the physical device's properties with Retoque's spoofing suppressed. It borrows
architecture data only from a unique vendor/device match; otherwise it uses that physical device's
name. Two identical cards may share a PCI model ID.
The [hardware check](../retoque/gpu/NrHardware.h) excludes non-NVIDIA, known GTX and pre-RTX hardware.
An RTX name (including `TITAN RTX`) can identify a candidate when architecture data is missing.
The [scale resolver](../retoque/dlssnr/DlssNr_WorkingScale.cpp)
can still recognize GeForce RTX 20/30 for cost alone; an accepted device without a known lower tier
uses 1.00. A cost hint never grants admission. The menu shows the last observation, not a new probe.

An adapter refusal skips NR on that device. It does not rewrite settings, disable another upscaler,
reserve that device as the model owner or require **Retry** before an eligible device can try.
It does not enable live migration of an already-created model to another GPU. Prefer selecting the
game's render adapter before launch; restart after changing the GPU.

| Platform | Driver and route boundary |
|---|---|
| Native Windows, x64 game | A known NVIDIA system driver below **610.88** disables NR for this session, even with an AMD/Intel desktop. Prefer **616.64 or newer**. A missing version is not proof of support. |
| Linux, x64 Windows game through Wine/Proton | Windows DLL, not a native Linux layer. Linux driver numbering is different; there is no corresponding numeric minimum here. Check the host driver and the actual translation path. Do not replace Proton system files. |
| Windows capture host | Experimental, Windows 10 2004 or later, SDR. For NR the **monitor showing the source window** must be driven by an identifiable RTX adapter. No cross-adapter copies. `--no-nr` can test transport on an identified output; that cannot validate NR. |
| Native Linux application | No supported NR backend here. The [standalone NGX probe](../tools/probes/native-ngx/README.md) is a separate experiment. It requires explicit selection among multiple RTX devices and does not evaluate NR. |

On either in-game platform, a reported NGX `FAIL_OutOfDate` at the guarded setup calls stops further
NR attempts for the process. Update the appropriate driver and restart; changing loaders or clicking
Retry is not a workaround. See the [driver gate](dlssnr/design/driver-gate.md).

## Reading a run

1. Identify the loaded proxy (`CheckWorkingMode OptiScaler working as`), build stamp, GPU, driver,
   API and model. Record hashes, settings and the exact route. Remove personal paths from shared logs.
2. In `OptiScaler.log`, check `DLSS-NR: NVIDIA driver`, `DLSS-NR: Wine/Proton` or a version warning.
   With NR enabled and a route reached, look for `DLSS-NR: WorkingScale=auto is` plus the real GPU,
   PCI IDs and both override states, or `DLSS-NR: render adapter ... declined:` and the reason.
   `DLSS-NR: Wine/Proton LUID ... not found; checking the only hardware adapter:` indicates the
   single-GPU fallback, not a successful model call.
   A diagnostic export can say `Pass: unavailable on this adapter:` even if an old feature is resident.
3. Verify actual work. On D3D12 compare `DLSS-NR working size:` and `DLSS-NR coverage` counters
   (`model_ok`, `model_failed`, `applied_recorded`). On Vulkan distinguish `feature up at` from
   `running natively at` or the present host's `the model runs at present`. Confirm sustained
   presentation and compare the same scene with the edit on and off. Setup, recording and even a
   successful evaluate alone do not prove visible output or acceptable frame time.
4. For mixed GPUs, compare optional overlay rows to an independent reading on that adapter. Ambiguous
   sources are skipped; without a render identity on a multi-GPU system the overlay can log
   `FPS overlay: no unambiguous render adapter; GPU sensors hidden`. Missing data is not zero.
   A missing temperature is not an NR refusal.

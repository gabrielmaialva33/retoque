# Known issues

> [!CAUTION]
> Keep **one OptiScaler proxy** per game folder. Two Retoque copies loaded together used to fight over the same hooks
> until the game died at startup; now the second one only forwards its exports, and the first logs
> `Another OptiScaler loaded in this process and only forwards its exports` with its path. The log line
> `CheckWorkingMode OptiScaler working as <name>` says which one runs.
>
> sm86 is a different loader, not a second Retoque copy: give it `version.dll` or `winmm.dll` and Retoque `dxgi.dll`.
> For RT/RR use **0.4.3-bugfix2** and `[DlssNr] ApplyAfterRR=true`; NR can continue with sm86 FG 2x–4x.
> `[DLSSD] Sm86Passthrough=false` restores the old path. See the [sm86 setup](Installation#rt-and-ray-reconstruction-with-sm86).

- **D3D games under Proton:** if the Vulkan overlay conflicts with Streamline DLSS-G under vkd3d-proton or DXVK,
  try `[Vulkan] SkipHooks=true` to use the D3D overlay. Do not set this in native Vulkan games: they have no D3D
  overlay fallback.
- **A prefix without `nvapi64.dll`** (Divinity is one) makes NGX refuse the model with `FAIL_PlatformError`.
  With NR and game profiles enabled, Retoque looks for Proton's `nvapi64.dll` when the prefix lacks it. If
  detection fails, set `[Libraries] NvapiPath` to Proton's `files/lib/wine/nvapi/x86_64-windows/nvapi64.dll`.
- **The present pass has no game depth or motion** in games without an upscaler, so the model can ghost when
  the camera moves. `[DlssNr] ZeroGuideReset=true` removes the ghosts at the cost of temporal smoothing; the
  D3D11 bridge uses native DLSS's guides when the game has them.
- **HDR10 and scRGB swapchains** are shown untouched at present time unless you turn on the experimental
  `[DlssNr] HdrPresent` (D3D12 and the D3D11 bridge); other HDR formats are always left alone.
- **The Vulkan present host** (`VulkanPresentHost`, for Vulkan games without an upscaler and D3D games under
  DXVK/vkd3d-proton) is an experiment: off by default, and it stands down while frame generation runs.
- **DOOM Eternal on NVIDIA's Linux driver 620.73.04** stops with a GPU fault (Xid 13, sometimes Xid 109)
  about a minute in (RTX 4090, 2026-11-20). The fault was also observed without Retoque; it ran on 615.78.
- **Windows** is tested on one RTX 3060. Native Windows reports are especially useful because Proton can accept
  calls Windows rejects.

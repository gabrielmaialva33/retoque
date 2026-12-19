# Using Retoque

In `OptiScaler.ini`, change the existing keys in place. Do not add a second copy of a key: the parser
keeps the last one.

```ini
[DlssNr]
Enabled=true
; Optional: F7 toggles NR. No key is bound by default.
ToggleKey=0x76
```

> [!TIP]
> * **`Home`** opens the menu with the release ini (`[Menu] ShortcutKey=0x24`); a preserved ini keeps
>   its key, and the repository fallback is **Insert**. Its Neural Rendering tab has the options
>   below, the comparison views and the GPU timing row.
> * With `[Log] LogToFile=true`, `OptiScaler.log` beside the game says which route the pass took and
>   why. When the model emits messages, they appear as `DLSS-NR model:` lines.
> * Other menu defaults: **Page Up** toggles the FPS overlay, **Page Down** cycles its layout and **End** toggles
>   frame generation, not NR.

<div align="center">
  <img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-menu-simple.png" alt="The Neural Rendering panel of the in-game menu in its simple view: Enable Neural Rendering ticked, the status line 'Running.', a Look preset, a Detail strength slider, and a Compare group with Apply the model, Hold frame, a Compare mode and 'Capture original and processed'." width="48%">
  <img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-menu-advisor.png" alt="The same panel with all settings shown and the NR cost advisor finished: a target base FPS, a table of scale and cadence options with median, mean and slowest GPU times and NR's share of the frame, the measured choice and an 'Apply measured choice' button." width="36%">
</div>

The menu's Neural Rendering panel: the simple view on the left, and on the right the experimental cost advisor
(D3D12). It tries scale and cadence combinations in a fixed preference order and suggests the first one that meets
its base-frame timing targets, if any: not the lowest GPU time. You decide whether to apply it; it has only been
tested with host fixtures. Both pictures are the production panel drawn by [`tools/menu-preview`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/menu-preview/README.md)
with made-up values and no game, as their header says.

The table covers selected `[DlssNr]` keys and their `auto` values before game profiles apply. Selected settings
are explained in [`Config.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/Config.md); the commented `OptiScaler.ini` lists the shipped keys
and defaults.

| Key | `auto` means | What it does |
|---|---|---|
| `Enabled` | false | Turns the module on. |
| `ToggleKey` | no key | Hotkey that switches the pass on and off. |
| `HookMethod` | 1 (D3D12) | Where the pass runs: 0 picks the route, 1 after the upscaler, 2 at present. Native Vulkan uses `VulkanPresentHost` for present instead. |
| `TransferStrength` | 1.0 | How far the frame moves toward the model's picture; 0 gives the game's frame back exactly. |
| `WorkingScale` | 1.0 on RTX 40+, 0.5 on RTX 20/30 | The fraction of the frame the model works at. |
| `WhitePointSource` | 1 | Where the white point comes from: 0 paper white, 1 the game's exposure, 2 an exposure scan. |
| `ModelLoader` | forwarder | `forwarder`, or `direct` (OptiScaler calls the model itself). |
| `HighlightRecovery` | false | Keeps bright highlights closer to the game's frame (from RTX Remix). |
| `Cadence` | 1 | D3D12 only: run the model on one frame in N and carry its result in between (1 is every frame). Needs game depth and motion and normally pauses during frame generation. |
| `StabilizerStrength` | 0 | D3D12 only: holds still pixels steady (0 is off). |
| `GpuTiming` | false | D3D12 only: fence-confirmed GPU timing for the pass. |
| `Compare` | 0 | 1 side by side, 2 wipe (0 is off). |

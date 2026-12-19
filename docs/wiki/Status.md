# Status

What Retoque covers, by the API the game renders with. "Measured" means it ran in the games listed further
down; everything else says what it is. [Capabilities and evidence](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/capabilities.md) has the record behind
each line.

| The game renders with | It has an upscaler (DLSS, FSR or XeSS inputs) | Where the pass runs | State |
|---|---|---|---|
| Direct3D 12 | yes | on the upscaler's output (`HookMethod=1`, the default) | Measured, with ray reconstruction and DLSS-G |
| Direct3D 12 | no | at present (`HookMethod=2`) | Measured; no game depth or motion there |
| Direct3D 11 | yes | through the D3D11-to-D3D12 bridge (a "w/Dx12" upscaler) | Measured |
| Direct3D 11 | yes, native DLSS kept | on native DLSS's output (`Dx11SceneStage`) | Experimental, off by default |
| Direct3D 11 | no | on the bridge's own swapchain (`HookMethod=2`) | Measured in Divinity and The Witcher 3 (DX11) |
| Direct3D 11 | native DLSS guides | bridge at present (`HookMethod=2`) | Measured in Sons Of The Forest |
| Vulkan | yes | on the upscaler's output | Measured |
| Vulkan | no | at present (`VulkanPresentHost`) | Experimental, off by default |
| Direct3D 9, Direct3D 10, OpenGL | | no route of their own; under Proton, DXVK turns Direct3D 9 to 11 into Vulkan, which the experimental Vulkan present host is meant for | Not covered on Windows; not measured under Proton |
| Any API, 32-bit game | | | Not covered: the app refuses to install into a 32-bit game |
| Any window, with no hook in the game | | a separate capture program (Windows only) | Experimental; built, not yet run on Windows |

Two things depend on the route. Sequential passes (`Passes`, up to 10) run on Direct3D 12; native Vulkan
runs one. The menu's cost advisor covers the Direct3D 12 routes and the D3D11 bridge, not native Vulkan.

Examples by game and route (Linux, Proton, RTX 4090). These are observations on earlier builds, not compatibility
guarantees for the latest release. See [dated game runs](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/games.md) for build, platform and GPU
details.

| Game | Route |
|---|---|
| Crimson Desert | after the upscaler (D3D12), with DLSS-G |
| Cyberpunk 2077 | after the upscaler (D3D12), with ray reconstruction and DLSS-G |
| Divinity: Original Sin 2 | D3D11 bridge at present (no upscaler), with synthesized frame generation |
| The Witcher 3 (DirectX 11) | D3D11 bridge at present (no upscaler) |
| Sons Of The Forest | D3D11 bridge at present, with the game's native DLSS guides |
| DOOM Eternal | Vulkan, plus the menu overlay |
| Hellraiser: Revival | D3D12 present profile (`HookMethod=2`, `ZeroGuideReset=true`); video coverage unconfirmed |
| PCSX2 | D3D12 present pass |

Built-in [game profiles](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/game-profiles.md) set startup defaults for selected
games when NR is enabled, logged as `DLSS-NR game profile:`. Explicit settings take priority. Builds are also run on native Windows with an
RTX 3060.

> [!NOTE]
> Proton is not a D3D12 validator: it accepts some calls that Windows rejects. Windows reports are
> especially welcome.

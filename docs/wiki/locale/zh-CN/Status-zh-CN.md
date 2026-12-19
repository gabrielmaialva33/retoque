# 状态

按游戏渲染所用的 API 列出 Retoque 的覆盖情况。“已实测”表示它在下文列出的游戏中运行过；其余各项会注明其实际状态。[功能与证据](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/capabilities.md)记录了每一行背后的依据。

| 游戏使用的渲染 API | 是否有超分（DLSS、FSR 或 XeSS 输入） | Pass 运行位置 | 状态 |
|---|---|---|---|
| Direct3D 12 | 是 | 超分的输出上（`HookMethod=1`，默认） | 已实测，包括光线重建和 DLSS-G |
| Direct3D 12 | 否 | Present 阶段（`HookMethod=2`） | 已实测；该位置没有游戏的深度和运动信息 |
| Direct3D 11 | 是 | 通过 D3D11 到 D3D12 桥接层（“w/Dx12”超分） | 已实测 |
| Direct3D 11 | 是，保留原生 DLSS | 原生 DLSS 的输出上（`Dx11SceneStage`） | 实验性，默认关闭 |
| Direct3D 11 | 否 | 桥接层自己的交换链上（`HookMethod=2`） | 已在 Divinity 和 The Witcher 3（DX11）中实测 |
| Direct3D 11 | 原生 DLSS 引导输入 | 桥接层的 Present 阶段（`HookMethod=2`） | 已在 Sons Of The Forest 中实测 |
| Vulkan | 是 | 超分的输出上 | 已实测 |
| Vulkan | 否 | Present 阶段（`VulkanPresentHost`） | 实验性，默认关闭 |
| Direct3D 9、Direct3D 10、OpenGL | | 没有自己的路线；在 Proton 下，DXVK 会把 Direct3D 9 到 11 转换为 Vulkan，实验性的 Vulkan Present host 正是为此设计的 | Windows 上未覆盖；Proton 下未实测 |
| 任意 API，32 位游戏 | | | 未覆盖：应用拒绝安装到 32 位游戏中 |
| 任意窗口，游戏内无 Hook | | 单独的截取程序（仅 Windows） | 实验性；已构建，尚未在 Windows 上运行 |

有两点取决于路线。顺序多 Pass（`Passes`，最多 10 个）在 Direct3D 12 上运行；原生 Vulkan 只运行一个。菜单中的开销顾问覆盖 Direct3D 12 路线和 D3D11 桥接层，不包括原生 Vulkan。

按游戏和路线列出的示例（Linux、Proton、RTX 4090）。这些是在较早构建上的观察结果，并不保证与最新发布版兼容。构建、平台和 GPU 的详细信息见[带日期的游戏运行记录](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/games.md)。

| 游戏 | 路线 |
|---|---|
| Crimson Desert | 超分之后（D3D12），配合 DLSS-G |
| Cyberpunk 2077 | 超分之后（D3D12），配合光线重建和 DLSS-G |
| Divinity: Original Sin 2 | D3D11 桥接层的 Present 阶段（无超分），配合合成帧生成 |
| The Witcher 3 (DirectX 11) | D3D11 桥接层的 Present 阶段（无超分） |
| Sons Of The Forest | D3D11 桥接层的 Present 阶段，使用游戏原生 DLSS 的引导输入 |
| DOOM Eternal | Vulkan，外加菜单叠加层 |
| Hellraiser: Revival | D3D12 Present 游戏配置（`HookMethod=2`、`ZeroGuideReset=true`）；视频画面的覆盖情况未确认 |
| PCSX2 | D3D12 Present Pass |

内置的[游戏配置](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/game-profiles.md)会在启用 NR 时为部分游戏设置启动默认值，并在日志中记为 `DLSS-NR game profile:`。显式设置优先。各构建也会在搭载 RTX 3060 的原生 Windows 上运行。

> [!NOTE]
> Proton 不是 D3D12 的验证器：它会接受一些 Windows 会拒绝的调用。特别欢迎来自 Windows 的反馈。

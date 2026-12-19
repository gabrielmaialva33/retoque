# 使用 Retoque

在 `OptiScaler.ini` 中，请原地修改已有的设置项。不要为同一个设置项再添加一份：解析器只保留最后一个。

```ini
[DlssNr]
Enabled=true
; Optional: F7 toggles NR. No key is bound by default.
ToggleKey=0x76
```

> [!TIP]
> * 使用发布版的 ini 时，**`Home`** 打开菜单（`[Menu] ShortcutKey=0x24`）；保留下来的 ini 会沿用其中的按键，仓库中的后备值是 **Insert**。菜单的 Neural Rendering 标签页中有下面列出的选项、对比视图和 GPU 耗时行。
> * 设置 `[Log] LogToFile=true` 后，游戏旁的 `OptiScaler.log` 会说明 Pass 走了哪条路线以及原因。当模型输出消息时，它们会以 `DLSS-NR model:` 行的形式出现。
> * 菜单的其他默认按键：**Page Up** 开关 FPS 叠加层，**Page Down** 切换其布局，**End** 开关帧生成（而不是 NR）。

<div align="center">
  <img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-menu-simple.png" alt="游戏内菜单的 Neural Rendering 面板（简洁视图）：已勾选 Enable Neural Rendering，状态行显示“Running.”，有一个 Look 预设、一个 Detail strength 滑块，以及包含 Apply the model、Hold frame、Compare mode 和“Capture original and processed”的 Compare 组。" width="48%">
  <img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-menu-advisor.png" alt="同一面板显示全部设置，NR 开销顾问已运行完毕：目标基础 FPS；一张表格，列出各比例与间隔选项的 GPU 耗时中位数、平均值和最慢值，以及 NR 占整帧的比例；实测选出的方案，以及“Apply measured choice”按钮。" width="36%">
</div>

菜单中的 Neural Rendering 面板：左边是简洁视图，右边是实验性的开销顾问（D3D12）。它按固定的优先顺序尝试比例与间隔组合，并建议第一个满足其基础帧耗时目标的组合（如果存在的话），而不是 GPU 耗时最低的组合。是否应用由你决定；它只在 host 测试夹具中测试过。两张图都是由 [`tools/menu-preview`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/menu-preview/README.md) 绘制的正式版面板，使用的是虚构数值，没有运行游戏，图片顶部也注明了这一点。

下表列出部分 `[DlssNr]` 设置项，以及应用游戏配置之前它们的 `auto` 值。部分设置的说明见 [`Config.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/Config.md)；带注释的 `OptiScaler.ini` 列出了随附的设置项和默认值。

| 设置项 | `auto` 的含义 | 作用 |
|---|---|---|
| `Enabled` | false | 开启该模块。 |
| `ToggleKey` | 无按键 | 开关该 Pass 的快捷键。 |
| `HookMethod` | 1（D3D12） | Pass 的运行位置：0 自动选择路线，1 在超分之后，2 在 Present 阶段。原生 Vulkan 改用 `VulkanPresentHost` 在 Present 阶段运行。 |
| `TransferStrength` | 1.0 | 画面向模型输出靠拢的程度；0 会原样返回游戏画面。 |
| `WorkingScale` | RTX 40+ 上为 1.0，RTX 20/30 上为 0.5 | 模型工作时使用的画面比例。 |
| `WhitePointSource` | 1 | 白点的来源：0 纸白，1 游戏的曝光，2 曝光扫描。 |
| `ModelLoader` | forwarder | `forwarder`，或 `direct`（由 OptiScaler 直接调用模型）。 |
| `HighlightRecovery` | false | 让明亮的高光更接近游戏原画面（来自 RTX Remix）。 |
| `Cadence` | 1 | 仅 D3D12：每 N 帧运行一次模型，中间的帧沿用其结果（1 表示每帧都运行）。需要游戏的深度和运动信息，通常在帧生成期间暂停。 |
| `StabilizerStrength` | 0 | 仅 D3D12：让静止的像素保持稳定（0 为关闭）。 |
| `GpuTiming` | false | 仅 D3D12：经 fence 确认的 Pass GPU 耗时。 |
| `Compare` | 0 | 1 并排对比，2 滑动对比（0 为关闭）。 |

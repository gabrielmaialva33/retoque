# 工作原理

与 OptiScaler 一样，Retoque 是一个由游戏以系统 DLL 的名称加载的 DLL。它把所有调用转发给真正的系统 DLL，只拦截它关心的调用：游戏的超分调用和 Present 调用。Neural Rendering Pass 就在这里运行。

<div align="center">
  <img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-routes.zh-CN.svg" width="100%" alt="你的游戏有什么，以及 Retoque 在哪里运行 DLSS 5 Neural Rendering：在 D3D12 和 Vulkan 上位于超分之后，经由 D3D11 到 D3D12 的桥接层，在没有超分的游戏中位于 Present 阶段，在帧生成之前；以及经转发器和 NVIDIA NGX 到达模型的默认路径（模型不随附）。" />
</div>

> [!NOTE]
> **为什么需要转发器？** 模型只响应模块路径中包含 `nvngx.dll` 的调用方，因此它的调用要经过 `nvngx.dll_dlssnr.dll`，这是一个由本项目构建的小 DLL，不含任何 NVIDIA 代码。在 D3D12 上，`[DlssNr] ModelLoader=direct` 会改由 `OptiScaler.dll` 发出同样的调用。

## Pass 在哪里运行

Retoque 会在两种互为替代的位置之一运行 Pass：紧接在超分之后，此时画面仍是线性的，HUD 也尚未绘制；或者在 Present 阶段，在可选的帧生成之前处理最终画面。

```mermaid
flowchart LR
    game([游戏]) --> render["渲染场景"]
    render --> up["DLSS / FSR / XeSS"]
    up --> nr1{{"超分后 NR<br/>HookMethod=1"}}
    nr1 --> hud["绘制 HUD"]
    hud --> fg["可选的帧生成"]
    render --> finished["完成画面与 HUD<br/>有无超分均可"]
    finished --> nr2{{"Present 阶段 NR<br/>HookMethod=2"}}
    nr2 --> fg
    fg --> screen([屏幕])

    classDef nr fill:#F0A845,stroke:#E07F2C,color:#1A140A
    class nr1,nr2 nr
```

这是两种互为替代的位置。在 D3D12 上，`HookMethod=auto` 默认为 `1`（超分之后），不会改动 HUD；`0` 自动选择路线；`2` 请求在 Present 阶段运行，可以覆盖没有超分的游戏，看到的是包括 HUD 在内的最终画面。原生 Vulkan 则改用 `VulkanPresentHost` 在 Present 阶段运行。实验性的 `Stage=1` 可以在超分之前运行 NR。默认加载器使用随附的转发器；D3D12 还提供 `ModelLoader=direct`。

上图回答的是**你的游戏走哪条路线**；菜单和 `OptiScaler.log` 会告诉你它实际走了哪条。

> [!TIP]
> 没有超分的 D3D11 游戏，会在 `HookMethod=2` 下于桥接层自己的交换链上运行 Pass；这在交换链创建时就已决定，因此更改后需要重启。带有超分的 D3D11 游戏，则在 OptiScaler 通过桥接层运行该超分时（即其菜单中某个“w/Dx12”超分）获得 Pass。

## Pass 内部

模型从不直接看到游戏的画面。Retoque 会为它准备输入、运行模型，然后把结果合成回游戏自己的画面，保留游戏的色彩和高光。

```mermaid
flowchart LR
    frame["游戏画面<br/>+ 深度、运动矢量、<br/>曝光"] --> prep["准备输入<br/>白点、工作比例、<br/>外围压缩"]
    prep --> model["DLSS 5 NR 模型<br/>NGX feature 18"]
    model --> comp["合成<br/>亮度比 + OkLab 色相<br/>（RenoDX 的设计）"]
    frame -.->|"保留的游戏画面"| comp
    comp --> mix["迁移强度<br/>0 = 游戏画面，逐位一致"]
    mix --> out["写回画面"]

    classDef nr fill:#F0A845,stroke:#E07F2C,color:#1A140A
    class model nr
```

可选阶段，默认全部关闭或处于中性状态：

- **模型运行间隔（cadence）** 每 N 帧运行一次模型，中间的帧沿运动矢量延续其结果。这是一个提升 FPS 的选项，代价是运动时损失一些稳定性。
- **输出稳定器**让静止的像素保持稳定，并以模型的输入作为门控，因此运动中的像素始终显示当前的结果。
- **高光恢复**（来自 RTX Remix）让明亮的高光更接近游戏原画面。

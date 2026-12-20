# 已知问题

> [!CAUTION]
> 每个游戏目录只保留**一个 OptiScaler 代理**。过去两个 Retoque 副本同时加载时会争夺同一批 Hook，直到游戏在启动时崩溃；现在第二个副本只转发它的导出函数，而第一个会记录 `Another OptiScaler loaded in this process and only forwards its exports` 及其路径。日志行 `CheckWorkingMode OptiScaler working as <name>` 会说明实际运行的是哪一个。
>
> sm86 是另一个加载器，不是第二个 Retoque 副本：让它使用 `version.dll` 或 `winmm.dll`，Retoque 使用 `dxgi.dll`。RT/RR 使用 **0.4.3-bugfix2** 和 `[DlssNr] ApplyAfterRR=true`；sm86 以 2x–4x 生成帧时 NR 可以继续运行。`[DLSSD] Sm86Passthrough=false` 可恢复旧路径。参见 [sm86 配置](Installation-zh-CN#配合-sm86-使用-rt-和光线重建)。

- **Proton 下的 D3D 游戏：** 如果 Vulkan 叠加层在 vkd3d-proton 或 DXVK 下与 Streamline DLSS-G 冲突，可以试试用 `[Vulkan] SkipHooks=true` 改用 D3D 叠加层。不要在原生 Vulkan 游戏中这样设置：它们没有 D3D 叠加层可以回退。
- **缺少 `nvapi64.dll` 的前缀**（Divinity 就是一例）会让 NGX 以 `FAIL_PlatformError` 拒绝加载模型。启用 NR 和游戏配置后，如果前缀中缺少 `nvapi64.dll`，Retoque 会去查找 Proton 自带的那份。如果检测失败，请把 `[Libraries] NvapiPath` 设为 Proton 的 `files/lib/wine/nvapi/x86_64-windows/nvapi64.dll`。
- **在没有超分的游戏中，Present Pass 没有游戏的深度和运动信息**，因此摄像机移动时模型可能产生拖影。`[DlssNr] ZeroGuideReset=true` 可以消除拖影，代价是失去时间平滑；当游戏有原生 DLSS 时，D3D11 桥接层会使用它的引导输入。
- **HDR10 和 scRGB 交换链**在 Present 阶段会原样显示，除非你开启实验性的 `[DlssNr] HdrPresent`（D3D12 和 D3D11 桥接层）；其他 HDR 格式始终不作处理。
- **Vulkan Present host**（`VulkanPresentHost`，用于没有超分的 Vulkan 游戏，以及 DXVK/vkd3d-proton 下的 D3D 游戏）还是一项实验：默认关闭，并且在帧生成运行时会自动退让。
- **NVIDIA Linux 驱动 620.73.04 上的 DOOM Eternal** 大约一分钟后会因 GPU 故障（Xid 13，有时是 Xid 109）而停止（RTX 4090，2026-11-20）。不使用 Retoque 时也观察到了该故障；在 615.78 上可以正常运行。
- **Windows** 只在一块 RTX 3060 上测试过。原生 Windows 的反馈尤其有用，因为 Proton 可能接受 Windows 会拒绝的调用。

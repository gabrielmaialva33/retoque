<div align="center">
<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-header.svg" width="100%" alt="Retoque：为 PC 游戏带来 DLSS 5 Neural Rendering。">
</div>

[English](Home) · [Português (Brasil)](Home-pt-BR) · [Español](Home-es) · **简体中文**

**Retoque** 在原本不支持的游戏中，用 NVIDIA 的 DLSS 5 Neural Rendering（神经渲染）模型处理游戏画面，支持 Linux（Proton）和 Windows。它是 [OptiScaler](https://github.com/optiscaler/OptiScaler) 的一个 fork：在游戏和图形 API 之间放一个代理 DLL，无需修改游戏。[README](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/README.zh-CN.md) 是简短版本；这些页面是详细指南。

> [!IMPORTANT]
> **应用和游戏包都不包含 `nvngx_dlssnr.dll`**。请导入你自己的模型，或在桌面应用提供时确认另行下载社区版本。Retoque 使用的是未公开的 NGX 功能，不受 NVIDIA 支持。请勿用于在线游戏。

| 页面 | 解答的问题 |
|:--|:--|
| [安装](Installation-zh-CN) | 系统要求、应用、脚本安装器、手动安装、Proton、模型 |
| [使用 Retoque](Using-Retoque-zh-CN) | 游戏内菜单、快捷键和 `[DlssNr]` 设置项 |
| [工作原理](How-it-works-zh-CN) | Pass 在哪里运行、游戏走哪条路线、Pass 内部发生了什么 |
| [状态](Status-zh-CN) | 各 API 的覆盖情况，以及实测过的游戏 |
| [已知问题](Known-issues-zh-CN) | 原因已知的问题，以及应对方法 |
| [桌面应用](The-desktop-app-zh-CN) | 应用的游戏库和游戏页面导览 |
| [构建与测试](Building-and-tests-zh-CN) | 构建 DLL、测试层级和仓库结构 |

设计说明、证据记录和发布说明保留在仓库的 [`docs/`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/README.md) 中；部分设置的说明见 [`Config.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/Config.md)。

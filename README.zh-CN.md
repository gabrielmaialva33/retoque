<div align="center">

<img src="docs/images/retoque-header.svg" width="100%" alt="Retoque：为 PC 游戏带来 DLSS 5 Neural Rendering。一幅小风景画，一侧用粗糙的像素绘制，另一侧经过了修饰。">

<p>
  <a href="https://github.com/gabrielmaialva33/retoque/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/gabrielmaialva33/retoque?filter=retoque-v*&style=flat-square&label=release&labelColor=1C2026&color=F0A845&logo=github&logoColor=white"></a>
  <a href="https://github.com/gabrielmaialva33/retoque/actions/workflows/nr-tests.yml"><img alt="Tests" src="https://img.shields.io/github/actions/workflow/status/gabrielmaialva33/retoque/nr-tests.yml?branch=dlss-neural-rendering&style=flat-square&label=tests&labelColor=1C2026&logo=githubactions&logoColor=white"></a>
  <a href="#快速上手"><img alt="Linux and Windows" src="https://img.shields.io/badge/platform-Linux_%7C_Windows-4ADE80?style=flat-square&labelColor=1C2026&logo=linux&logoColor=white"></a>
  <a href="https://github.com/gabrielmaialva33/retoque/wiki/How-it-works-zh-CN"><img alt="D3D12, D3D11 and Vulkan" src="https://img.shields.io/badge/API-D3D12_%7C_D3D11_%7C_Vulkan-404959?style=flat-square&labelColor=1C2026"></a>
  <a href="#系统要求"><img alt="NVIDIA RTX" src="https://img.shields.io/badge/GPU-NVIDIA_RTX-76B900?style=flat-square&labelColor=1C2026&logo=nvidia&logoColor=white"></a>
  <a href="LICENSE"><img alt="GPL-3.0" src="https://img.shields.io/badge/license-GPL--3.0-8E97A4?style=flat-square&labelColor=1C2026"></a>
  <a href="https://github.com/optiscaler/OptiScaler"><img alt="Built on OptiScaler" src="https://img.shields.io/badge/built_on-OptiScaler-5865F2?style=flat-square&labelColor=1C2026&logo=github&logoColor=white"></a>
</p>

<p>
  <a href="README.md">English</a> · <a href="README.pt-BR.md">Português (Brasil)</a> · <a href="README.es.md">Español</a> · <b>简体中文</b>
</p>

<p>本文是<a href="README.md">英文 README</a> 的翻译（2026-12-19）。如两者有出入，以英文版为准。</p>

**免费开源** · 📖 **[Wiki](https://github.com/gabrielmaialva33/retoque/wiki/Home-zh-CN)** · ⬇️ **[下载](https://github.com/gabrielmaialva33/retoque/releases/latest)** · 🧪 **[Nightly](https://github.com/gabrielmaialva33/retoque/releases/tag/nightly)**

> Retoque 在原本不支持的游戏中，用 NVIDIA 的 DLSS 5 Neural Rendering（神经渲染）模型处理游戏画面。只需在游戏和图形 API 之间放一个代理 DLL，无需修改游戏；另有一个桌面应用负责找到你的游戏，并逐个安装。

<img src="docs/images/retoque-app-library.png" width="88%" alt="Retoque 应用在 Linux 上的游戏库：顶部显示 RTX 4090，下面是搜索框，“Needs attention”“Installed only”“Add folder…”和“Your folders”控件，以及“With Retoque 12”下的游戏封面网格。">

</div>

> [!IMPORTANT]
> **应用和游戏包都不包含 `nvngx_dlssnr.dll`**。请导入你自己的模型，或在桌面应用提供时确认另行下载社区版本（[系统要求](#系统要求)）。Retoque 使用的是未公开的 NGX 功能，不受 NVIDIA 支持。

> [!CAUTION]
> **请勿用于在线游戏**。和所有代理 DLL 一样，它可能触发反作弊软件并导致账号被封。Retoque 是免费的，本仓库是它唯一的发布地：没有网站、商店页面或付费版本。

## 目录

- [概览](#概览)
- [快速上手](#快速上手)
- [工作原理](#工作原理)
- [桌面应用](#桌面应用)
- [系统要求](#系统要求)
- [文档](#文档)
- [维护者须知](#维护者须知)
- [致谢](#致谢)
- [许可证](#许可证)

## 概览

<table>
<tr>
<td width="33%" valign="top">

### 🎨 Neural Rendering 路线

在 **D3D12** 和 **Vulkan** 上，模型在游戏的超分之后运行；**D3D11** 游戏通过 D3D11 到 D3D12 的桥接层运行；没有超分的游戏（包括模拟器）则在 **Present 阶段**运行。

</td>
<td width="33%" valign="top">

### 🐧 Linux 与 Proton 优先

Retoque 可以跳过 Vulkan Hook、让叠加层走 D3D，并在 vkd3d-proton 下与 DLSS-G 协调。Proton 和原生 Windows 的结果见[带日期的游戏运行记录](docs/games.md)。

</td>
<td width="33%" valign="top">

### 🖼️ 保留游戏自己的色彩

RenoDX 风格的合成、取自游戏自身曝光的白点，以及可选的高光恢复。强度为 0 时，返回的画面与原画面**逐位一致**。

</td>
</tr>
<tr>
<td valign="top">

### ⚡ 开销可以实测

工作比例、外围压缩和模型运行间隔。在 D3D12 上可以测量 NR 的 GPU 耗时，并按 kernel 组进行性能分析；实验性的开销顾问会建议第一个满足其基础帧耗时目标的比例与间隔组合（如果存在的话）。

</td>
<td valign="top">

### 🎞️ 兼顾帧生成

该 Pass 在帧生成拿到画面之前运行。可选功能包括实验性的 RTX 40 DLSS-G 多帧生成解锁、为没有运动矢量的游戏合成运动，以及在 D3D12 和 D3D11 桥接层上通过 FSR-FG 实现的 LSFG 插帧。

</td>
<td valign="top">

### 🧰 桌面应用

找到你的游戏（Steam、Heroic、Lutris、Epic、GOG 和你添加的文件夹），并安装、更新和移除 Retoque。应用改动前可以先审阅对游戏所做的更改；游戏运行期间，安装和设置更改都会被阻止。

</td>
</tr>
</table>

| | |
|---|---|
| **从这里开始** | 桌面应用：Windows 上为 `Retoque-Setup-<version>.exe`，Linux 上为 `retoque-app-<version>-linux-x64.tar.gz` |
| **加载方式** | 放在游戏可执行文件旁的一个代理 DLL（默认为 `dxgi.dll`），附带它的 `OptiScaler.ini` |
| **模型** | 不包含。NVIDIA 原版 **310.9.16** 需要 Blackwell；RTX 20/30/40 需要兼容版本。Preset 2 对应 10 月版权重 |
| **游戏内按键** | **Home** 打开菜单；`[DlssNr] ToggleKey=0x76` 可让 **F7** 开关该 Pass（默认不绑定按键） |
| **Proton** | Steam 启动选项 `WINEDLLOVERRIDES="dxgi=n,b" %command%`；应用的 **Overview**（概览）页会显示需要设置的内容 |
| **撤销** | 应用和脚本安装器会把改动记录在 `.retoque/receipt.txt`，并把备份保存在 `.retoque/backup/`；卸载时会保留之后的修改。手动安装请自行恢复备份 |

## 快速上手

1. 从[最新发布版](https://github.com/gabrielmaialva33/retoque/releases/latest)下载应用。**Windows：** 运行 `Retoque-Setup-<version>.exe`（为当前用户安装，无需管理员权限）。**Linux：** 解压 `retoque-app-<version>-linux-x64.tar.gz` 并运行 `retoque-app`。
2. 关闭游戏。Windows 安装程序已包含 Retoque 的游戏文件。在 Linux 上，如果缺少这些文件，请点击窗口底部的 **Retoque files**（Retoque 文件），选择 **Download release…**（下载发布版）并确认，或者选择一个本地文件夹。
3. 选中游戏并点击 **Install and optimize…**（安装并优化）。如果应用提供了可选的社区模型下载，请单独审阅。确认安装计划中已启用 Neural Rendering，然后确认安装。
4. 如果还需要模型，请参阅[系统要求](#系统要求)。使用 Proton 时，请按 **Overview** 页上的启动器说明操作。启动游戏：使用发布版 INI 时按 **Home**；如果保留了原有的 INI，则按你原来的菜单键。

安装前请备份游戏目录，并保留被替换的原始 DLL。

<details>
<summary><b>不使用应用：脚本安装器和手动安装</b></summary>

`Retoque-v<version>.zip` 包含相同的文件以及脚本安装器。把它解压到单独的文件夹并关闭游戏，然后运行 `install-windows.cmd`（Windows）或 `bash install-linux.sh`（Linux / Proton）。告诉它游戏可执行文件所在的文件夹；除非游戏需要别的代理名，否则保留 `dxgi.dll`；并对 **Turn Neural Rendering on?**（是否开启 Neural Rendering？）回答 **yes**。两者都会拒绝正在运行的游戏、不属于 OptiScaler 的文件以及第二个代理，也都可以预览改动（`--dry-run` / 试运行）。

命令行参数、手动复制和 Proton 的详细说明见[安装](https://github.com/gabrielmaialva33/retoque/wiki/Installation-zh-CN)。

</details>

## 工作原理

与 OptiScaler 一样，Retoque 是一个由游戏以系统 DLL 的名称加载的 DLL。它把所有调用转发给真正的 DLL，只拦截它关心的调用：游戏的超分调用和 Present 调用。Pass 就在这里运行。

```mermaid
flowchart LR
  game([游戏]) --> render["渲染场景"]
  render --> up["DLSS / FSR / XeSS"]
  up --> nr1{{"超分后 NR"}}
  nr1 --> hud["绘制 HUD"]
  hud --> fg["可选的帧生成<br/>DLSS-G 或 FSR-FG"]
  render --> finished["完成画面与 HUD<br/>有无超分均可"]
  finished --> nr2{{"Present 阶段 NR"}}
  nr2 --> fg
  fg --> screen([屏幕])

  subgraph model["模型"]
    fwd["nvngx.dll_dlssnr.dll<br/>转发器"] --> ngx[("NVIDIA NGX<br/>nvngx_dlssnr.dll")]
  end
  nr1 -.-> fwd
  nr2 -.-> fwd

  classDef pass fill:#F0A845,stroke:#E07F2C,color:#1A140A
  classDef step fill:#2B323D,stroke:#404959,color:#D6DBE2
  classDef edge fill:#121418,stroke:#F0A845,color:#F8C66C
  classDef data fill:#404959,stroke:#8E97A4,color:#fff
  class nr1,nr2 pass
  class render,up,hud,fg,finished,fwd step
  class game,screen edge
  class ngx data
```

- 这是两种互为替代的位置。在超分之后（D3D12 的默认值），Pass 看到的是线性画面，带有游戏的深度和运动信息，且 HUD 尚未绘制；在 Present 阶段，它能覆盖没有超分的游戏，看到的是最终画面。
- 带有 DLSS、FSR 2/3 或 XeSS 的游戏可以走超分路线，因为 OptiScaler 会把这些调用转到同一条路径上。超分切换、帧生成和伪装（spoofing）请参阅 [OptiScaler 的 README](https://github.com/optiscaler/OptiScaler#readme)。
- 模型只响应路径中包含 `nvngx.dll` 的调用方，因此需要这个小小的转发器；它由本项目构建，不含任何 NVIDIA 代码。D3D12 还提供 `ModelLoader=direct`。

各 API 的路线、Pass 内部的各个阶段以及实测过的游戏，见[工作原理](https://github.com/gabrielmaialva33/retoque/wiki/How-it-works-zh-CN)和[状态](https://github.com/gabrielmaialva33/retoque/wiki/Status-zh-CN)。

## 桌面应用

<div align="center">
<img src="docs/images/retoque-app-game.png" width="88%" alt="Retoque 应用中 Cyberpunk 2077 的页面：“Retoque up to date”，以及 Optimize…、Play 和 More 操作；RTX 4090、Retoque（已是最新）、Neural Rendering（已开启，模型 310.9.16.0）、帧生成（DLSS-G，游戏自带）和 DLSS（SR、RR、FG）的信息卡片；Overview 标签页中有可直接粘贴的 Steam 启动选项。">
</div>

游戏页面在五个标签页上方列出游戏具备的内容（显卡、Retoque、Neural Rendering、帧生成及其 DLSS 文件）。**Overview**（概览）包含启动说明和 ReShade。**Settings**（设置）对部分选项作出说明，并可撤销上一次更改。**Components**（组件）涵盖 NR 模型、DLSS、sm86 和 LSFG。**Before / after**（前后对比）用于对比成对的截图；**Capture now**（立即截图）会在游戏运行时写入一个临时请求文件。**Logs**（日志）显示当前和以往的会话。图片均为 Linux 上英文界面的真实应用截图。

桌面应用由本仓库构建，自 `retoque-v0.3.0` 起提供 Windows 和 Linux 版本。要从源码检出直接运行，使用 `cd tools/app && cargo run -p retoque-app`。

应用的构建方式、它遵守的规则以及它的测试无法证明的内容，见 [`tools/app/README.md`](tools/app/README.md)；各个标签页的完整介绍见[桌面应用](https://github.com/gabrielmaialva33/retoque/wiki/The-desktop-app-zh-CN)。

## 系统要求

- 一块 **NVIDIA RTX 显卡**。`WorkingScale=auto` 在 RTX 40 及更新的显卡上以全尺寸运行模型，在 RTX 20 和 30 上以半尺寸运行。
- **`nvngx_dlssnr.dll`**，即 Neural Rendering 模型。**310.9.16：** NVIDIA 原版需要 Blackwell。RTX 20/30/40 需要兼容版本。Preset 2 对应 10 月版权重（见[模型说明](docs/dlssnr/design/model-310-9-16.md)）。
- 在 **Components → Your models**（组件 → 你的模型）中导入文件，选择 **Use in this game…**（在此游戏中使用）并确认设置更改。应用会把文件保存在它的数据目录中，并为下次启动设置 `[DlssNr] ModelFile`。使用 `ModelFile=auto` 时，也可以直接把 `nvngx_dlssnr.dll` 放在游戏可执行文件或代理 DLL 旁边。兼容性检查并不能证明游戏已加载该模型。
- 在 Windows 上，或在 Linux 上通过 Proton 运行的 64 位 Windows 游戏，以及较新的 NVIDIA 驱动。Linux 上的运行记录基于 615.78 和 620.73.04；尚未确定最低驱动版本。
- v0.3.5 的 Linux 应用需要 glibc 2.43 或更新版本。在较旧的发行版上，请[从源码构建应用](tools/app/README.md#build-and-run)。

## 文档

使用指南都在 **[Wiki](https://github.com/gabrielmaialva33/retoque/wiki/Home-zh-CN)** 中；设计说明和证据记录保留在 [`docs/`](docs/README.md)。

| 你想要… | 页面 |
|:--|:--|
| 用脚本或手动安装，并配置 Proton | [安装](https://github.com/gabrielmaialva33/retoque/wiki/Installation-zh-CN) |
| 了解菜单、快捷键和 `[DlssNr]` 设置项 | [使用 Retoque](https://github.com/gabrielmaialva33/retoque/wiki/Using-Retoque-zh-CN) |
| 查看你的游戏走哪条路线、Pass 做了什么 | [工作原理](https://github.com/gabrielmaialva33/retoque/wiki/How-it-works-zh-CN) |
| 按 API 和游戏查看哪些已实测 | [状态](https://github.com/gabrielmaialva33/retoque/wiki/Status-zh-CN) · [功能与证据](docs/capabilities.md) |
| 解决已知问题 | [已知问题](https://github.com/gabrielmaialva33/retoque/wiki/Known-issues-zh-CN) |
| 浏览桌面应用 | [桌面应用](https://github.com/gabrielmaialva33/retoque/wiki/The-desktop-app-zh-CN) |
| 构建或运行测试 | [构建与测试](https://github.com/gabrielmaialva33/retoque/wiki/Building-and-tests-zh-CN) |
| 查找某个设置 | 部分设置的说明见 [`Config.md`](Config.md)；随附的设置项及默认值见带注释的 `OptiScaler.ini` |

## 维护者须知

```bash
./build-local.sh Release                           # MSVC under Wine on Linux (Windows: OptiScaler.sln, x64)
python3 tests/run_all.py --tier host --jobs 4      # decision logic and contracts against fakes, no GPU
python3 tools/check_docs.py                        # documentation links and the generated test catalogue
cd tools/app && cargo test --workspace             # the desktop app
```

> [!WARNING]
> 不要盲目运行 `git submodule update --init --recursive`：`external/FidelityFX-SDK` 体积很大，并且是有意只保留了部分内容。请使用 clang-format **22**。

host 层级对画质和性能不作任何说明；Wine 层级会构建真实的 DLL，并驱动真实的 D3D12 和 Vulkan。工作规则请先看 [`CLAUDE.md`](CLAUDE.md)，构建和上游合并见 [`docs/maintenance.md`](docs/maintenance.md)，测试套件见 [`tests/README.md`](tests/README.md)。

<details>
<summary><b>仓库结构</b></summary>

| 路径 | 内容 |
|:--|:--|
| `retoque/` | 本 fork 新增的全部内容：Neural Rendering 模块、合成帧生成、LSFG、菜单的翻译，相对路径与 `OptiScaler/` 中保持一致 |
| `OptiScaler/` | OptiScaler 自身的源码树加上我们的修改，路径与上游一致，便于合并 |
| `tools/` | 构建、部署、安装器、发布脚本和桌面应用（`tools/app/`） |
| `tests/` | 测试套件及其运行器；[`tests/CATALOG.md`](tests/CATALOG.md) 为自动生成 |
| `docs/` | 按主题分类的设计说明、Linux / Proton 记录、发布说明和历史 |
| `Config.md` | 所有 INI 设置项 |

</details>

## 致谢

Retoque 建立在他人的成果之上。完整的许可证文本见 [`Licenses/`](Licenses/)。

<details>
<summary><b>Retoque 中用到其成果的项目和个人</b></summary>

- **[OptiScaler](https://github.com/optiscaler/OptiScaler)**，由 [cdozdil](https://github.com/cdozdil) 创建，以及它的贡献者。GPL-3.0。
- **[Dagherbou 的 OptiScaler_DLSSNR](https://github.com/Dagherbou/OptiScaler_DLSSNR)**：本模块起步时所基于的 DLSS-NR fork。
- **[RenoDX](https://github.com/clshortfuse/renodx)**（clshortfuse）：色彩合成。clshortfuse 还制作了打过补丁的 310.8.2.0 模型版本。
- **[NVIDIA RTX Remix](https://github.com/NVIDIAGameWorks/dxvk-remix)**：高光恢复步骤。
- **[optimizer-fps-dlss5](https://github.com/BeliyG3/optimizer-fps-dlss5)**（BeliyG3，MIT）：外围压缩映射，以及模型运行间隔中的结果延续。
- **[DLSS5-Feeder](https://github.com/jlrouzies-fr/DLSS5-Feeder)**（jlrouzies-fr，MIT）：输出稳定器的门控，以及降低比例时引导输入（guide）的修复。
- **[dlss5-bridge](https://github.com/NIGos/dlss5-bridge)**（NIGos，MIT）：NGX 加载器的 feature 18 路线。
- **[OptiScaler-DLSSNR-PreSR-Multipass](https://github.com/wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass)**（wilsjo2，GPL-3.0）：直接模型加载器、DLSS 放大，以及外围压缩的集成。
- **[OptiScaler-F5-DLSSNR-Multipass](https://github.com/janblade/OptiScaler-F5-DLSSNR-Multipass)**（janblade，GPL-3.0）：“Measure detail”、按线程的作用域、模型运行间隔和 ViT 跳过的思路、共享的 D3D12 菜单锁、Pass 间钳制 / `PassFeedback` 和相同时间年龄（temporal age）的交接（PR #7、#18、#41、#55、#61），以及在 OptiScaler 创建 FG 交换链时清除游戏的 DLSS-G Hook（PR #347）。
- **[kkyleeb21 的 OptiScaler_DLSSNR](https://github.com/kkyleeb21/OptiScaler_DLSSNR)**（kkyleeb21，GPL-3.0）：无 FG 时的暂停保护、Unreal Engine DLSS 路径发现，以及超分后运动矢量的去抖动（`D18`，经改编）。
- **ShyVortex**（经由 hhkbble 的 OptiScaler）：Alt-Tab 时 Present 重入的修复。**[HelixSR-Scaler](https://github.com/lonewolf0622/HelixSR-Scaler)**（lonewolf0622，GPL-3.0）：FG 对象生命周期的修复。**ShyVortex** 在 **wilsjo2** 的基础上完成：XeFG 外部 Present 保护和 COM 身份检查。
- **[scottmudge 的 OptiScaler_DLSSNR](https://github.com/scottmudge/OptiScaler_DLSSNR)**：Present Hook 和描述符复用，已在本项目中重写。
- **[Skynizz](https://github.com/Skynizz/optiscaler-dlss5)**、**hhkbble** 和 **sqmq13**：曝光锁存、残差传递和有符号值的修复，经改编。
- **[KleberMotta](https://github.com/KleberMotta/OptiScaler-DLSS5-MFG-RTX40)**、[ImDreamt](https://github.com/ImDreamt/MFGAdaUnlock-RenoDx)、[mavismmg](https://github.com/mavismmg/MFGAdaUnlock-RenoDx) 和 [dashdogy](https://github.com/dashdogy/RTX40MFG-Unlock)：DLSS-G snippet 规则。
- **[AMD FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK)**（MIT 部分）：`SynthMotion` 背后的光流。
- **[dxvk-nvapi](https://github.com/jp7677/dxvk-nvapi)**（jp7677）：NVIDIA Optical Flow 头文件（MIT）。
- **[lsfg-vk](https://github.com/PancakeTAS/lsfg-vk)**（PancakeTAS）：LSFG 研究所遵循的 LSFG 3.1 Pass 结构，取自 `v1.0.0`（MIT）和 `8b0da266`（GPL-3.0-or-later）。应用和游戏包不包含 Lossless Scaling 的着色器：应用可以准备一份获得许可的本地副本，或在你确认后下载一个单独的、受 Lossless Scaling 条款约束的 LSFG 包。
- **y4my4my4m**、**RizziU** 和 **jackra1n**：来自他们 OptiScaler pull request 的 Linux/Proton 修复（[#1138](https://github.com/optiscaler/OptiScaler/pull/1138)、[#1131](https://github.com/optiscaler/OptiScaler/pull/1131)、[#1163](https://github.com/optiscaler/OptiScaler/pull/1163)）。

</details>

## 许可证

GPL-3.0，继承自 OptiScaler：见 [`LICENSE`](LICENSE)。第三方部分保留各自的许可证，列于 [`Licenses/`](Licenses/)。你分发的任何构建都必须附带 `Licenses/RenoDX_ATTRIBUTION.txt`。

DLSS、NVIDIA 和 RTX 是 NVIDIA Corporation 的商标。Retoque 是独立项目，与 NVIDIA 无关联，也未获得 NVIDIA 的认可或支持。其他名称归各自所有者所有。


<div align="center">
<img src="docs/images/retoque-footer.svg" width="100%" alt="">
</div>

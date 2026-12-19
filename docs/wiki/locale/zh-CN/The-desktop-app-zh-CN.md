# 桌面应用

一个带窗口的安装与管理工具，支持 Linux 和 Windows。它会找到你的游戏（Steam、Heroic、Lutris、Epic、GOG 以及你添加的文件夹），在每个游戏中安装、更新和移除 Retoque，修改游戏的设置，选择它的 NR 模型，并读取它的日志。应用改动前可以先审阅对游戏所做的更改：游戏运行期间，应用会阻止安装、卸载和设置更改。它由本仓库构建，自 `retoque-v0.3.0` 起提供 Windows 和 Linux 版本；要从源码检出直接运行，使用 `cd tools/app && cargo run -p retoque-app`。

图片均为 Linux 上英文界面的真实应用（`retoque-app` 0.3.5），其中的游戏来自维护者的电脑。

## 游戏库

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-library.png" width="100%" alt="游戏库：“With Retoque 12”下的游戏封面网格，以及搜索框和“Needs attention”“Installed only”“Add folder…”“Your folders”控件。">

顶部显示应用找到的显卡。**Needs attention**（需要处理）会列出有更新、安装不完整或未登记的游戏，以及健康检查有警告或错误的游戏；**Add folder…**（添加文件夹）用于添加启动器不认识的游戏。

## 游戏页面

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-game.png" width="100%" alt="Cyberpunk 2077 的页面：Optimize…、Play 和 More 操作；显卡、Retoque、Neural Rendering、帧生成和 DLSS 的信息卡片；Overview 标签页中有可直接粘贴的 Steam 启动选项。">

信息卡片说明游戏具备的内容：显卡、Retoque（是否为最新）、Neural Rendering 及其模型、帧生成，以及游戏的 DLSS 文件。**Optimize…**（优化）会在一个计划中审阅这块显卡和这个游戏所需的设置。在 Proton 下，Overview 会显示启动说明；它也包含 ReShade。

**Overview**（概览）包含启动说明和 ReShade。**Settings**（设置）对部分选项作出说明，并可撤销上一次更改。**Components**（组件）涵盖 NR 模型、DLSS、sm86 和 LSFG。**Before / after**（前后对比）用于对比成对的截图；**Capture now**（立即截图）会在游戏运行时写入一个临时请求文件。**Logs**（日志）显示当前和以往的会话。

## 设置

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-settings.png" width="100%" alt="Settings 标签页：筛选框、“Only changed”、“Undo last change…”，以及 Neural Rendering 部分，其中有 Automatic / On / Off 选项和 NR 阶段。">

部分选项，按组排列，并说明每个选项的 **Automatic**（自动）是什么意思。更改会保存到下次启动时生效，游戏运行期间无法更改；**Undo last change…**（撤销上一次更改）会回退一步。

## 组件

<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-app-components.png" width="100%" alt="Components 标签页：此游戏使用的 NR 模型 310.9.16.0，来自 Your models，并标注为与该显卡兼容。">

游戏使用的 NR 模型、游戏的 DLSS 文件、sm86 和 LSFG。在 **Your models**（你的模型）中导入文件，选择 **Use in this game…**（在此游戏中使用）并确认：应用会把文件保存在它的数据目录中，并为下次启动设置 `[DlssNr] ModelFile`。兼容性检查并不能证明游戏已加载该模型。安装包不包含 Lossless Scaling 的着色器：应用可以准备一份获得许可的本地副本，或在你确认后下载一个单独的、受 Lossless Scaling 条款约束的 LSFG 包。

应用的构建方式、它遵守的规则以及它的测试无法证明的内容，见 [`tools/app/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/app/README.md)。

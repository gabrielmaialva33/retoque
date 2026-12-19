# 安装

## 系统要求

- 一块 **NVIDIA RTX 显卡**。开销在很大程度上取决于架构：`WorkingScale=auto` 在 RTX 40 及更新的显卡上以全尺寸运行模型，在 RTX 20 和 30 上以半尺寸运行。
- **`nvngx_dlssnr.dll`**，即 Neural Rendering 模型。应用和游戏包都不包含它：请导入你自己的模型，或在桌面应用提供时确认另行下载社区版本。NVIDIA 原版 **310.9.16** 需要 Blackwell；RTX 20/30/40 需要兼容版本，**Preset 2** 对应 10 月版权重（见[模型说明](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/model-310-9-16.md)）。较早的 310.8.2.0 是社区对 310.8.0.0 打的补丁，后者会出错。
- 在应用中打开 **Components → Your models**（组件 → 你的模型）：导入文件，选择 **Use in this game…**（在此游戏中使用）并确认设置更改。应用会把文件保存在它的数据目录中，并为下次启动设置 `[DlssNr] ModelFile`。使用 `ModelFile=auto` 时，也可以直接把 `nvngx_dlssnr.dll` 放在游戏可执行文件或代理 DLL 旁边。兼容性检查并不能证明游戏已加载该模型。
- **`nvngx.dll_dlssnr.dll`**，即转发器，由本项目构建。
- 在 Windows 上，或在 Linux 上通过 Proton 运行的 64 位 Windows 游戏，以及较新的 NVIDIA 驱动。Linux 上的运行记录基于 615.78 和 620.73.04；尚未确定最低驱动版本。
- v0.3.5 的 Linux 应用需要 glibc 2.43 或更新版本。在较旧的发行版上，请[从源码构建应用](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/app/README.md#build-and-run)。

安装前请备份游戏目录，并保留被替换的原始 DLL。

## 使用桌面应用

从[最新发布版](https://github.com/gabrielmaialva33/retoque/releases/latest)下载应用：Windows 上为 `Retoque-Setup-<version>.exe`（为当前用户安装，无需管理员权限；由于安装程序未签名，SmartScreen 可能要求你点击 **More info → Run anyway**（中文系统中为“更多信息 → 仍要运行”）），Linux 上为 `retoque-app-<version>-linux-x64.tar.gz`（解压后运行 `retoque-app`）。

1. 关闭游戏。Windows 安装程序已包含 Retoque 的游戏文件。在 Linux 上，如果缺少这些文件，请点击窗口底部的 **Retoque files**（Retoque 文件），选择 **Download release…**（下载发布版）并确认，或者选择一个本地文件夹。
2. 选中游戏并点击 **Install and optimize…**（安装并优化）。如果应用提供了可选的社区模型下载，请单独审阅。确认安装计划中已启用 Neural Rendering，然后确认安装。
3. 如果还需要模型，请参阅[系统要求](#系统要求)。使用 Proton 时，请按 **Overview**（概览）页上的启动器说明操作。启动游戏：使用发布版 INI 时按 **Home**；如果保留了原有的 INI，则按你原来的菜单键。

应用和脚本安装器会把改动记录在 `.retoque/receipt.txt`，并把备份保存在 `.retoque/backup/`；卸载时会保留之后的修改。参见[桌面应用](The-desktop-app-zh-CN)。

## 使用脚本安装器

<details open>
<summary><b>Linux（Proton）</b></summary>

1. 把发布版 zip 解压到单独的文件夹，关闭游戏，然后在该文件夹中运行 `bash install-linux.sh`。
2. 输入游戏可执行文件所在的文件夹和代理名。接受 NR 提示即可设置 `[DlssNr] Enabled=true`。已有的设置项会被原地替换；保留下来的用户 ini 会先备份，以便卸载。
3. 把你自己的 `nvngx_dlssnr.dll` 放在游戏旁边。安装器会从 NVIDIA 的标准位置复制驱动的 Wine `_nvngx.dll`；用 `--no-nvngx` 可以跳过这一步。如果找不到该文件，安装器会告诉你。驱动更新后请重新运行安装器，以刷新它之前安装的副本。
4. 对于 `dxgi.dll`，使用 Steam 启动选项 `WINEDLLOVERRIDES="dxgi=n,b" %command%`。

命令行安装：`bash install-linux.sh --enable-nr "/path/to/game/bin64" dxgi.dll`。用 `--dry-run` 预览；用 `bash install-linux.sh --uninstall "/path/to/game/bin64"` 撤销。安装器会拒绝正在运行的游戏、未知的冲突文件和第二个 OptiScaler 代理。用 `--keep-reshade` 保留 ReShade；只有在检查过提示中指出的冲突之后，才使用 `--replace-foreign`。被替换的文件记录在 `.retoque/backup/` 下；卸载时会恢复它们，并且不会改动之后的用户修改。

</details>

<details>
<summary><b>Windows</b></summary>

从发布版 zip 安装：

1. 把 zip 解压到任意位置，关闭游戏，然后双击 `install-windows.cmd`。告诉它游戏可执行文件所在的文件夹（把文件夹拖进窗口即可），然后选择 Install（安装）、Uninstall（卸载）或试运行（dry run）。
   - 它会把 `OptiScaler.dll` 安装为 `dxgi.dll`（或你指定的名称），并安装转发器和 `OptiScaler\` 文件夹；只有在游戏没有 `OptiScaler.ini` 时才会安装它。
   - 以下情况下它会拒绝安装：游戏正在运行；挡路的文件不属于 OptiScaler（ReShade 或其他 mod）；该目录下已有另一个代理名加载了 OptiScaler。提示信息会给出绕过每种情况的命令行参数（`-KeepReShade`、`-ReplaceForeign`、`-AllowSecondProxy`）。
   - 被它替换的文件都会放进游戏目录下的 `.retoque\backup\`，Uninstall 会把它们放回原处。
   - 它从不附带、复制或删除 `nvngx_dlssnr.dll`；请把你自己的放在游戏可执行文件旁边。
2. 对 **Turn Neural Rendering on?**（是否开启 Neural Rendering？）回答 **yes**，或在命令行中传入 `-EnableNR`。已有的 `[DlssNr] Enabled` 行会被原地替换；卸载时会恢复安装器编辑过的保留 ini。

也可以手动安装：

1. 把 `OptiScaler.dll`、`OptiScaler.ini`、`nvngx.dll_dlssnr.dll` 和你自己的 `nvngx_dlssnr.dll` 复制到游戏可执行文件旁边。
2. 把 `OptiScaler.dll` 重命名为一个代理名，例如 `dxgi.dll` 或 `winmm.dll`。如果想改用 `setup_windows.bat`，请先从脚本 ZIP 中把它复制到同一文件夹。
3. 在 `OptiScaler.ini` 中开启该模块（见[使用 Retoque](Using-Retoque-zh-CN)）。手动安装没有安装记录：要撤销，请恢复你自己的备份。

</details>

> [!CAUTION]
> 每个游戏目录只保留**一个**代理名；参见[已知问题](Known-issues-zh-CN)。

## 快速参考

从[发布页](https://github.com/gabrielmaialva33/retoque/releases)下载带版本号的 **Retoque zip**，并把整个压缩包解压到单独的文件夹。关闭游戏。

1. **Windows：** 运行 `install-windows.cmd`。**Linux / Proton：** 在解压出的文件夹中打开终端，运行 `bash install-linux.sh`（解压 zip 可能会丢失可执行权限）。
2. 提供游戏可执行文件所在的文件夹，选择一个代理（默认为 `dxgi.dll`），并对 **Turn Neural Rendering on?**（是否开启 Neural Rendering？）回答 **yes**。安装器会保留你的设置，并记录卸载方式。
3. 把你自己的 **`nvngx_dlssnr.dll`** 放在游戏可执行文件旁边。它不包含在内。使用 **310.9.16** 时，**Preset 2** 对应 10 月版权重；RTX 20/30/40 需要兼容的模型版本。选择版本前，请先阅读[模型兼容性与预设说明](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/model-310-9-16.md)。
4. 使用 Proton 时，把 Steam 启动选项设为 `WINEDLLOVERRIDES="dxgi=n,b" %command%`（如果选了其他代理，请替换 `dxgi`）。Linux 安装器会在可用时复制驱动的 Wine `_nvngx.dll`。

使用发布版的 ini 时，**Home** 打开菜单。保留下来的 ini 会沿用你现有的菜单键（仓库中的后备值是 Insert）。**只有设置了 `[DlssNr] ToggleKey=0x76`，F7 才会开关 NR**；默认没有绑定任何开关键。如果某个 mod 已经占用了该代理名，安装器会在写入任何内容之前说明冲突。

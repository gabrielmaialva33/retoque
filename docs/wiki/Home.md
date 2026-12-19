<div align="center">
<img src="https://raw.githubusercontent.com/gabrielmaialva33/retoque/dlss-neural-rendering/docs/images/retoque-header.svg" width="100%" alt="Retoque: DLSS 5 Neural Rendering for PC games.">
</div>

**English** · [Português (Brasil)](Home-pt-BR) · [Español](Home-es) · [简体中文](Home-zh-CN)

**Retoque** runs NVIDIA's DLSS 5 Neural Rendering model over a game's picture, in games that never shipped with it,
on Linux (Proton) and Windows. It is a fork of [OptiScaler](https://github.com/optiscaler/OptiScaler): one proxy DLL
between the game and the graphics API, with no game patch. The [README](https://github.com/gabrielmaialva33/retoque#readme)
is the short version; these pages are the guides.

> [!IMPORTANT]
> **The app and game packages do not include `nvngx_dlssnr.dll`.** Import your own model or confirm a separate
> community download when the desktop app offers one. Retoque uses an undocumented NGX feature and is not supported
> by NVIDIA. Do not use it with online games.

| Page | What it answers |
|:--|:--|
| [Installation](Installation) | Requirements, the app, the script installers, a manual install, Proton, the model |
| [Using Retoque](Using-Retoque) | The in-game menu, the hotkeys and the `[DlssNr]` keys |
| [How it works](How-it-works) | Where the pass runs, which route a game takes, what happens inside the pass |
| [Status](Status) | What is covered per API, and the games it was measured in |
| [Known issues](Known-issues) | Problems with a known cause, and what to do |
| [The desktop app](The-desktop-app) | A tour of the app's library and game page |
| [Building and tests](Building-and-tests) | Building the DLL, the test tiers and the repository layout |

Design notes, evidence records and release notes stay in the repository's
[`docs/`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/README.md); selected settings are explained in
[`Config.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/Config.md).

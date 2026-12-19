<div align="center">

<img src="docs/images/retoque-header.svg" width="100%" alt="Retoque: DLSS 5 Neural Rendering for PC games. A small landscape drawn in coarse pixels on one side and retouched on the other.">

<p>
  <a href="https://github.com/gabrielmaialva33/retoque/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/gabrielmaialva33/retoque?filter=retoque-v*&style=flat-square&label=release&labelColor=1C2026&color=F0A845&logo=github&logoColor=white"></a>
  <a href="https://github.com/gabrielmaialva33/retoque/actions/workflows/nr-tests.yml"><img alt="Tests" src="https://img.shields.io/github/actions/workflow/status/gabrielmaialva33/retoque/nr-tests.yml?branch=dlss-neural-rendering&style=flat-square&label=tests&labelColor=1C2026&logo=githubactions&logoColor=white"></a>
  <a href="#quick-start"><img alt="Linux and Windows" src="https://img.shields.io/badge/platform-Linux_%7C_Windows-4ADE80?style=flat-square&labelColor=1C2026&logo=linux&logoColor=white"></a>
  <a href="https://github.com/gabrielmaialva33/retoque/wiki/How-it-works"><img alt="D3D12, D3D11 and Vulkan" src="https://img.shields.io/badge/API-D3D12_%7C_D3D11_%7C_Vulkan-404959?style=flat-square&labelColor=1C2026"></a>
  <a href="#requirements"><img alt="NVIDIA RTX" src="https://img.shields.io/badge/GPU-NVIDIA_RTX-76B900?style=flat-square&labelColor=1C2026&logo=nvidia&logoColor=white"></a>
  <a href="LICENSE"><img alt="GPL-3.0" src="https://img.shields.io/badge/license-GPL--3.0-8E97A4?style=flat-square&labelColor=1C2026"></a>
  <a href="https://github.com/optiscaler/OptiScaler"><img alt="Built on OptiScaler" src="https://img.shields.io/badge/built_on-OptiScaler-5865F2?style=flat-square&labelColor=1C2026&logo=github&logoColor=white"></a>
</p>

<p>
  <b>English</b> · <a href="README.pt-BR.md">Português (Brasil)</a> · <a href="README.es.md">Español</a> · <a href="README.zh-CN.md">简体中文</a>
</p>

**Free and open source** · 📖 **[Wiki](https://github.com/gabrielmaialva33/retoque/wiki)** ·
⬇️ **[Download](https://github.com/gabrielmaialva33/retoque/releases/latest)** ·
🧪 **[Nightly](https://github.com/gabrielmaialva33/retoque/releases/tag/nightly)**

> Retoque runs NVIDIA's DLSS 5 Neural Rendering model over a game's picture, in games that never shipped with it.
> One proxy DLL between the game and the graphics API, no game patch, and a desktop app that finds your games and
> installs it in each.

<img src="docs/images/retoque-app-library.png" width="88%" alt="The Retoque app's library on Linux: the header with the RTX 4090, a search box, the 'Needs attention', 'Installed only', 'Add folder…' and 'Your folders' controls, and a grid of game covers under 'With Retoque 12'.">

</div>

> [!IMPORTANT]
> **The app and game packages do not include `nvngx_dlssnr.dll`.** Import your own model or confirm a separate
> community download when the desktop app offers one ([requirements](#requirements)). Retoque uses an undocumented
> NGX feature and is not supported by NVIDIA.

> [!CAUTION]
> **Do not use it with online games.** Like any proxy DLL it can trip anti-cheat software and get an account banned.
> Retoque is free, and this repository is its only home: there is no website, store page or paid build.

## Contents

- [Overview](#overview)
- [Quick start](#quick-start)
- [How it works](#how-it-works)
- [The desktop app](#the-desktop-app)
- [Requirements](#requirements)
- [Documentation](#documentation)
- [For maintainers](#for-maintainers)
- [Credits](#credits)
- [License](#license)

## Overview

<table>
<tr>
<td width="33%" valign="top">

### 🎨 Neural Rendering routes

The model runs after the game's upscaler on **D3D12** and **Vulkan**, on **D3D11** games through a D3D11-to-D3D12
bridge, and **at present time** for games with no upscaler, emulators included.

</td>
<td width="33%" valign="top">

### 🐧 Linux and Proton first

Retoque can skip Vulkan hooks, route the overlay through D3D and coordinate with DLSS-G under vkd3d-proton. See the
[dated game runs](docs/games.md) for Proton and native Windows results.

</td>
<td width="33%" valign="top">

### 🖼️ The game's own colour

RenoDX-style composition, a white point from the game's own exposure and optional highlight recovery. At strength
zero the frame comes back **bit for bit**.

</td>
</tr>
<tr>
<td valign="top">

### ⚡ Cost you can measure

Working scale, peripheral compression and model cadence. On D3D12, measure NR GPU time and profile kernel groups;
the experimental advisor suggests the first scale and cadence combination that meets its base-frame timing
targets, if any.

</td>
<td valign="top">

### 🎞️ Frame generation aware

The pass runs before frame generation sees the frame. Options include an experimental RTX 40 DLSS-G Multi Frame
Generation unlock, synthesized motion for games without motion vectors, and LSFG interpolation through FSR-FG on
D3D12 and the D3D11 bridge.

</td>
<td valign="top">

### 🧰 A desktop app

Finds your games (Steam, Heroic, Lutris, Epic, GOG and your folders) and installs, updates and removes Retoque.
Review game changes before applying them; installs and settings changes are blocked while the game runs.

</td>
</tr>
</table>

| | |
|---|---|
| **Start with** | The desktop app: `Retoque-Setup-<version>.exe` on Windows, `retoque-app-<version>-linux-x64.tar.gz` on Linux |
| **Loads as** | One proxy DLL beside the game's executable (`dxgi.dll` by default), with its `OptiScaler.ini` |
| **The model** | Not included. NVIDIA's original **310.9.16** requires Blackwell; RTX 20/30/40 need a compatible build. Preset 2 selects the October weights |
| **Keys in game** | **Home** opens the menu; `[DlssNr] ToggleKey=0x76` makes **F7** switch the pass (no key by default) |
| **Proton** | Steam launch options `WINEDLLOVERRIDES="dxgi=n,b" %command%`; the app's **Overview** shows what to set |
| **Undo** | The app and script installers record changes in `.retoque/receipt.txt` and keep backups in `.retoque/backup/`; uninstall preserves later edits. For a manual install, restore your own backups |

## Quick start

1. Download the app from the [latest release](https://github.com/gabrielmaialva33/retoque/releases/latest).
   **Windows:** run `Retoque-Setup-<version>.exe` (it installs for your user, no administrator rights).
   **Linux:** extract `retoque-app-<version>-linux-x64.tar.gz` and run `retoque-app`.
2. Close the game. The Windows setup includes Retoque's game files. On Linux, if the files are missing, click
   **Retoque files** at the bottom of the window, choose **Download release…** and confirm, or select a local folder.
3. Select the game and click **Install and optimize…**. If offered, review the optional community model download
   separately. Check that Neural Rendering is enabled in the install plan, then confirm.
4. If you still need a model, see [Requirements](#requirements). On Proton, follow the launcher instructions on
   **Overview**. Start the game and press **Home** with the release INI, or your existing menu key if you kept your INI.

Back up the game folder before installing and keep the original DLLs you replace.

<details>
<summary><b>Without the app: script installers and manual install</b></summary>

`Retoque-v<version>.zip` carries the same files with script installers. Extract it into a separate folder and close
the game, then run `install-windows.cmd` (Windows) or `bash install-linux.sh` (Linux / Proton). Give it the folder
that holds the game's executable, keep `dxgi.dll` unless the game needs another proxy name, and answer **yes** to
**Turn Neural Rendering on?**. Both refuse running games, files that are not OptiScaler's and a second proxy, and
both preview with `--dry-run` / a dry run.

The flags, the manual copy and the Proton details are in
[Installation](https://github.com/gabrielmaialva33/retoque/wiki/Installation).

</details>

## How it works

Like OptiScaler, Retoque is one DLL that the game loads under a system DLL's name. It forwards everything to the real
DLL, except the calls it is interested in: the game's upscaler calls and its presents. That is where the pass runs.

```mermaid
flowchart LR
  game([Game]) --> render["Render scene"]
  render --> up["DLSS / FSR / XeSS"]
  up --> nr1{{"NR after upscale"}}
  nr1 --> hud["Draw HUD"]
  hud --> fg["Optional frame generation<br/>DLSS-G or FSR-FG"]
  render --> finished["Finish frame and HUD<br/>with or without upscaling"]
  finished --> nr2{{"NR at present"}}
  nr2 --> fg
  fg --> screen([Screen])

  subgraph model["the model"]
    fwd["nvngx.dll_dlssnr.dll<br/>forwarder"] --> ngx[("NVIDIA NGX<br/>nvngx_dlssnr.dll")]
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

- These are alternative placements. After the upscaler (the D3D12 default), the pass sees a linear picture with the
  game's depth and motion, before the HUD is drawn; at present, it covers games with no upscaler and sees the
  finished picture.
- Games with DLSS, FSR 2/3 or XeSS can take the upscaler route, because OptiScaler turns their calls into the same
  path. See [OptiScaler's README](https://github.com/optiscaler/OptiScaler#readme) for upscaler switching, frame
  generation and spoofing.
- The model only answers callers whose path contains `nvngx.dll`, hence the small forwarder, built by this project
  with no NVIDIA code in it. D3D12 also offers `ModelLoader=direct`.

The routes per API, the stages inside the pass and the measured games are in
[How it works](https://github.com/gabrielmaialva33/retoque/wiki/How-it-works) and
[Status](https://github.com/gabrielmaialva33/retoque/wiki/Status).

## The desktop app

<div align="center">
<img src="docs/images/retoque-app-game.png" width="88%" alt="Cyberpunk 2077's page in the Retoque app: 'Retoque up to date' with Optimize…, Play and More actions; tiles for the RTX 4090, Retoque (up to date), Neural Rendering (on, model 310.9.16.0), frame generation (DLSS-G, the game's own) and DLSS (SR, RR, FG); the Overview tab with the Steam launch option to paste.">
</div>

A game's page says what the game has (graphics card, Retoque, Neural Rendering, frame generation, its DLSS files)
above five tabs. **Overview** includes launch instructions and ReShade. **Settings** explains selected options and
lets you undo the last change. **Components** covers NR models, DLSS, sm86 and LSFG. **Before / after** compares
capture pairs; **Capture now** writes a temporary request file while the game runs. **Logs** shows current and
previous sessions. The pictures are the real app on Linux, in English.

The desktop app is built from this repository and has shipped for Windows and Linux since `retoque-v0.3.0`. To run
it from a checkout, use `cd tools/app && cargo run -p retoque-app`.

The app's build, the rules it keeps and what its tests do not prove are in [`tools/app/README.md`](tools/app/README.md);
a tour of every tab is in [The desktop app](https://github.com/gabrielmaialva33/retoque/wiki/The-desktop-app).

## Requirements

- An **NVIDIA RTX GPU**. `WorkingScale=auto` runs the model at full scale on RTX 40 and later and at half scale on
  RTX 20 and 30.
- **`nvngx_dlssnr.dll`**, the Neural Rendering model. **310.9.16:** the original NVIDIA build requires Blackwell.
  RTX 20/30/40 need a compatible build. Preset 2 selects the October weights (see the
  [model notes](docs/dlssnr/design/model-310-9-16.md)).
- In **Components → Your models**, import your file, choose **Use in this game…** and confirm the settings change. The
  app keeps the file in its data folder and sets `[DlssNr] ModelFile` for the next launch. With `ModelFile=auto`, you
  can instead put `nvngx_dlssnr.dll` beside the game executable or the proxy. The compatibility check does not prove
  the game loaded the model.
- A 64-bit Windows game on Windows or Linux with Proton, and a recent NVIDIA driver. Linux runs are documented on
  615.78 and 620.73.04; no minimum driver has been established.
- The v0.3.5 Linux app requires glibc 2.43 or newer. On older distributions,
  [build the app from source](tools/app/README.md#build-and-run).

## Documentation

The guides live in the **[Wiki](https://github.com/gabrielmaialva33/retoque/wiki)**; design notes and evidence stay in
[`docs/`](docs/README.md).

| You want to… | Page |
|:--|:--|
| Install by script or by hand, and set up Proton | [Installation](https://github.com/gabrielmaialva33/retoque/wiki/Installation) |
| Know the menu, the hotkeys and the `[DlssNr]` keys | [Using Retoque](https://github.com/gabrielmaialva33/retoque/wiki/Using-Retoque) |
| See which route your game takes and what the pass does | [How it works](https://github.com/gabrielmaialva33/retoque/wiki/How-it-works) |
| Check what is measured, per API and per game | [Status](https://github.com/gabrielmaialva33/retoque/wiki/Status) · [capabilities and evidence](docs/capabilities.md) |
| Get past a known problem | [Known issues](https://github.com/gabrielmaialva33/retoque/wiki/Known-issues) |
| Tour the desktop app | [The desktop app](https://github.com/gabrielmaialva33/retoque/wiki/The-desktop-app) |
| Build it or run the tests | [Building and tests](https://github.com/gabrielmaialva33/retoque/wiki/Building-and-tests) |
| Look up a setting | Selected settings in [`Config.md`](Config.md); shipped keys and defaults in the commented `OptiScaler.ini` |

## For maintainers

```bash
./build-local.sh Release                           # MSVC under Wine on Linux (Windows: OptiScaler.sln, x64)
python3 tests/run_all.py --tier host --jobs 4      # decision logic and contracts against fakes, no GPU
python3 tools/check_docs.py                        # documentation links and the generated test catalogue
cd tools/app && cargo test --workspace             # the desktop app
```

> [!WARNING]
> Do not run `git submodule update --init --recursive` blindly: `external/FidelityFX-SDK` is very large and
> deliberately left partial. Use clang-format **22**.

The host tier says nothing about image quality or performance; the Wine tier builds real DLLs and drives real D3D12
and Vulkan. Start with [`CLAUDE.md`](CLAUDE.md) for the working rules, [`docs/maintenance.md`](docs/maintenance.md)
for builds and upstream merges, and [`tests/README.md`](tests/README.md) for the suites.

<details>
<summary><b>Repository layout</b></summary>

| Path | What it is |
|:--|:--|
| `retoque/` | Everything this fork adds: the Neural Rendering module, synthesized frame generation, LSFG, the menu's translations, at the same relative paths as in `OptiScaler/` |
| `OptiScaler/` | OptiScaler's own tree with our changes, at upstream's paths so merges stay easy |
| `tools/` | Build, deploy, installers, release scripts and the desktop app (`tools/app/`) |
| `tests/` | The test suites and their runner; [`tests/CATALOG.md`](tests/CATALOG.md) is generated |
| `docs/` | Design notes by topic, Linux / Proton records, release notes and history |
| `Config.md` | Every INI key |

</details>

## Credits

Retoque stands on other people's work. Full licence texts are in [`Licenses/`](Licenses/).

<details>
<summary><b>Projects and people whose work is in Retoque</b></summary>

- **[OptiScaler](https://github.com/optiscaler/OptiScaler)**, created by [cdozdil](https://github.com/cdozdil), and
  its contributors. GPL-3.0.
- **[Dagherbou's OptiScaler_DLSSNR](https://github.com/Dagherbou/OptiScaler_DLSSNR)**, the DLSS-NR fork this module
  started from.
- **[RenoDX](https://github.com/clshortfuse/renodx)** (clshortfuse): the colour composition. clshortfuse also made the
  patched 310.8.2.0 model build.
- **[NVIDIA RTX Remix](https://github.com/NVIDIAGameWorks/dxvk-remix)**: the highlight recovery step.
- **[optimizer-fps-dlss5](https://github.com/BeliyG3/optimizer-fps-dlss5)** (BeliyG3, MIT): the peripheral
  compression mapping and the model cadence carry.
- **[DLSS5-Feeder](https://github.com/jlrouzies-fr/DLSS5-Feeder)** (jlrouzies-fr, MIT): the output stabilizer's gate
  and the reduced-scale guide fixes.
- **[dlss5-bridge](https://github.com/NIGos/dlss5-bridge)** (NIGos, MIT): the NGX loader's feature-18 route.
- **[OptiScaler-DLSSNR-PreSR-Multipass](https://github.com/wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass)** (wilsjo2,
  GPL-3.0): the direct model loader, DLSS enlargement and the peripheral compression integration.
- **[OptiScaler-F5-DLSSNR-Multipass](https://github.com/janblade/OptiScaler-F5-DLSSNR-Multipass)** (janblade,
  GPL-3.0): "Measure detail", per-thread scopes, the model cadence and ViT-skip ideas, the shared D3D12 menu lock,
  interpass clamping / `PassFeedback` and same-temporal-age hand-off (PRs #7, #18, #41, #55, #61), and clearing a
  game's DLSS-G hooks when OptiScaler makes the FG swapchain (PR #347).
- **[kkyleeb21's OptiScaler_DLSSNR](https://github.com/kkyleeb21/OptiScaler_DLSSNR)** (kkyleeb21, GPL-3.0): the
  pause-without-FG guards, Unreal Engine DLSS path discovery, and post-upscale motion-vector de-jittering (`D18`,
  adapted).
- **ShyVortex** (via hhkbble's OptiScaler): the alt-tab present re-entry fix.
  **[HelixSR-Scaler](https://github.com/lonewolf0622/HelixSR-Scaler)** (lonewolf0622, GPL-3.0): FG object lifetime
  fixes. **ShyVortex**, building on **wilsjo2**: the XeFG foreign-present guard and COM identity check.
- **[scottmudge's OptiScaler_DLSSNR](https://github.com/scottmudge/OptiScaler_DLSSNR)**: the present hook and
  descriptor reuse, rewritten here.
- **[Skynizz](https://github.com/Skynizz/optiscaler-dlss5)**, **hhkbble** and **sqmq13**: the exposure latch, the
  residual transfer and signed-value fixes, adapted.
- **[KleberMotta](https://github.com/KleberMotta/OptiScaler-DLSS5-MFG-RTX40)**,
  [ImDreamt](https://github.com/ImDreamt/MFGAdaUnlock-RenoDx),
  [mavismmg](https://github.com/mavismmg/MFGAdaUnlock-RenoDx) and
  [dashdogy](https://github.com/dashdogy/RTX40MFG-Unlock): the DLSS-G snippet rule.
- **[AMD FidelityFX SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK)** (MIT parts): the optical flow
  behind `SynthMotion`.
- **[dxvk-nvapi](https://github.com/jp7677/dxvk-nvapi)** (jp7677): the NVIDIA Optical Flow headers (MIT).
- **[lsfg-vk](https://github.com/PancakeTAS/lsfg-vk)** (PancakeTAS): the LSFG 3.1 pass structure the LSFG study
  follows, from `v1.0.0` (MIT) and `8b0da266` (GPL-3.0-or-later). The app and game packages do not include Lossless
  Scaling shaders: the app can prepare a licensed local copy or, with confirmation, download a separate LSFG package
  subject to Lossless Scaling's terms.
- **y4my4my4m**, **RizziU** and **jackra1n**: Linux/Proton fixes from their OptiScaler pull requests
  ([#1138](https://github.com/optiscaler/OptiScaler/pull/1138),
  [#1131](https://github.com/optiscaler/OptiScaler/pull/1131),
  [#1163](https://github.com/optiscaler/OptiScaler/pull/1163)).

</details>

## License

GPL-3.0, inherited from OptiScaler: see [`LICENSE`](LICENSE). Third-party parts keep their own licences, listed in
[`Licenses/`](Licenses/). `Licenses/RenoDX_ATTRIBUTION.txt` must ship with any build you distribute.

DLSS, NVIDIA and RTX are trademarks of NVIDIA Corporation. Retoque is an independent project, not affiliated with,
endorsed by or supported by NVIDIA. Other names belong to their owners.


<div align="center">
<img src="docs/images/retoque-footer.svg" width="100%" alt="">
</div>

# Retoque v0.3.6

Retoque brings DLSS Neural Rendering (NR), Lossless Scaling frame generation and Proton fixes to games through
OptiScaler, with a desktop app (Windows and Linux) that finds your games and installs, updates and removes Retoque
in each one after showing you exactly what will change.

This release brings Retoque up to date with upstream OptiScaler (23 commits), makes the Linux app show up in your
application menu with its icon, and adds groundwork, off by default and not working yet, for running a game's own
DLSS frame generation on RTX 30 cards.

## Assets

| File | What it is |
|---|---|
| `Retoque-Setup-0.3.6.exe` | **Windows: start here.** Installs the app for your user (Start menu, Desktop, Apps & features), or updates an installed v0.3.x |
| `retoque-app-0.3.6-windows-x64.zip` | The same Windows app as a portable archive (`retoque-app.exe` with the Retoque files it installs, licences and translations) |
| `retoque-app-0.3.6-linux-x64.tar.gz` | The Linux app and the `retoque` CLI with licences; Retoque's files come from the payload below. Built on Arch Linux: needs glibc 2.43 or newer (older distributions: build from source, `tools/app/README.md`) |
| `retoque-payload-0.3.6-x64.zip` | Retoque itself, as the app installs it: `OptiScaler.dll`, the NR forwarder, `RetoqueWindowHost.exe`, OptiScaler's support folder (XeSS and FidelityFX libraries), release `OptiScaler.ini`, licences, translations |
| `SHA256SUMS` | Checksums of the four files above |
| `Retoque-v0.3.6.zip` | The same Retoque files with the script installers (`install-windows.cmd`, `install-linux.sh`), built by CI |
| `Retoque-v0.3.6.zip.manifest.json` | CI's record of that zip: source commit, member hashes, host-test result |

The DLLs are the ones CI built for `Retoque-v0.3.6.zip`, so every asset carries the same `OptiScaler.dll`. Nothing
from NVIDIA, Lossless Scaling or dlssg_for_sm86 is in these files (the app downloads those separately, when you ask);
`nvngx_dlssnr.dll` (the NR model) is never shipped.

## Start playing

**Windows.** Download `Retoque-Setup-0.3.6.exe` and run it. It installs the app, or updates an installed v0.3.x
through the app's own updater, or offers **Open Retoque** when this version is already there. Then pick a game and
press **Update**. The setup is not signed: the first time, Windows SmartScreen may say "Windows protected your PC";
choose **More info**, then **Run anyway**.

**Linux.** Extract the tarball and run `retoque-app`. From then on it is in your application menu.

## What changed

### In the app

- **Linux menu entry and icon.** At start, the Linux app writes its own `.desktop` entry (pointing at the
  executable you ran) and its icons under `~/.local/share`, so launchers and bars such as Waybar find Retoque with
  its icon. An entry you made yourself is left alone. Retoque is listed once, under Games, not twice.

### In games

- **Experimental, not working yet: the game's own DLSS frame generation on RTX 30 (Ampere).**
  `[DLSSG] BelowAdaUnlock=true` is groundwork for running a game's D3D12 Streamline DLSS-G on an RTX 30 card (sm_86,
  not RTX 20). It is **off by default** and read only at game start. It accepts only the two exact `nvngx_dlssg.dll`
  builds it knows, 310.9.16 and 310.9.1, adjusted in memory (no file on disk changes); on Windows, when the driver
  offers its own older copy, the game's copy is used. **In the one game test so far it did not turn frame generation
  on:** on an RTX 3060 with driver 621.14 the driver still answers that DLSS-G needs an RTX 40, so the option backs
  off and frame generation stays off until the game restarts. For frame generation on RTX 20/30 today, use
  dlssg_for_sm86 through the app. Never use the option in online games or with anti-cheat. To undo, set it to `false`
  or remove the line, and restart the game.
- **Experimental: more NR capture slots on D3D12.** `[DlssNr] PresentGuideGrowth=true` lets present-time NR keep up
  to 8 captures instead of 4 when frames are missed under load, within a VRAM budget. Off by default; only worth
  turning on to measure it ([procedure](https://github.com/gabrielmaialva33/retoque/blob/retoque-v0.3.6/docs/dlssnr/design/present-guide-budget.md)).
- **XeSS frame generation** ignores presents from the game's other swapchains instead of counting them as generated
  frames (ported from ShyVortex and wilsjo2). Lost Soul Aside is one game this affects.
- **Windows preview self-test.** The window host now measures frame age from when it takes the frame. On the first
  native Windows run the compositor's clock ran ahead, so the NR preview self-test failed although NR was visible.
  Not rerun on Windows yet.

From upstream OptiScaler, merged with Retoque's own NR, frame-generation and Proton behavior kept (the
[integration record](https://github.com/gabrielmaialva33/retoque/blob/retoque-v0.3.6/docs/linux-proton/upstream-20261219.md)
lists every commit):

- **Menu:** a new `modern` theme (`[Menu] Theme=dark|light|modern`), clearer colored text, and `None` as the input
  when no upscaler runs. The menu now looks right on Vulkan sRGB swapchains.
- **Frame generation:** live switching between D3D12 and Vulkan with FG is more robust; DLSS-G on Vulkan, FSR frame
  generation on Vulkan sRGB swapchains (no longer too dark) and on RADV, and FSR4 FG on Windows 10 were fixed.
- **LatencyFlex 2:** no more GPU hangs on D3D12 and no more low frame rate on Vulkan.
- **FSR 4:** a shared-memory leak of about 10 MB on every switch to FSR 4 (AMD) is gone, plus a Vulkan
  pipeline-slot workaround.
- **Streamline:** the game's original interposer is tried first. Present-mode changes on Vulkan are handled better.
- **OptiSharpen:** new model GT-16-Rich and updated models.
- **Stability:** a crash when a DLL is unloaded from a thread without TLS, and a crash with Anti-Lag on Vulkan GPUs
  that do not support it.

### Check your settings

- `[Menu] LightTheme` became `Theme`. An old `LightTheme=true` still selects the light theme, and saving from the
  menu moves it to the new key.
- `OptiSharpenModel=3` is the new GT-16-Rich. Values 0, 1 and 2 keep their meaning.
- `BelowAdaUnlock` and `PresentGuideGrowth` are new and off; nothing changes unless you turn them on.

## Validation

- Full strict host tier: **175/175 PASS**, no skips, on the release source.
- Release-commit checks: `python3 tools/check_docs.py` passed; app `cargo fmt --check`,
  `cargo clippy --workspace -- -D warnings` (Linux) and `cargo test --workspace` (**687 passed**, 0 failed,
  7 ignored) passed.
- A local Release build of the same code (built before two comment-only edits) ran on an RTX 4090 under Proton in
  The Witcher 3 (D3D12): the game's DLSS-G 310.9.16 was used in place of the driver's 310.2.1, MFG held a ~3.0x
  on-screen ratio with `OverrideInterpolationCount=2`, and NR recorded no model failures. This is a local binary,
  **not the shipped CI binary**, and it does not exercise the RTX 30 option.
- RTX 30 option on native Windows (RTX 3060, driver 621.14, Mortal Shell II, 2026-12-20, the same source as this
  release): the game's DLSS-G 310.9.16 qualified and was prepared, and the driver's DriverStore copy (310.2.1) was
  answered with it, but NGX still reported `minArch 0x190` and Streamline turned DLSS-G off. Frame generation did
  not start; the game kept running.
- CI release workflow on the tagged commit `e6a50049`: strict host tier **175/175 PASS**, Release build with
  MSBuild 18.13.1.56102, manifest `dirty=false`. Shipped binaries (from the CI build, the same in every asset):
  `OptiScaler.dll` `6cce9e996fdc8ce1fbe464fa8b675b4a703057b30d39f0fb171ca70d38c31e13`,
  `nvngx.dll_dlssnr.dll` forwarder `93c2f308d9b3cb18b83be89d7f08692a55b5fab098202d0f02dedd79e651bef8`,
  `RetoqueWindowHost.exe` `1758e7878755c30566ee95ff80fa56e2e126318be30e4237269f0352c18c584a`.

## Known issues

- **Retoque picks DLSS files from inside a dlssg_for_sm86 folder.** When dlssg_for_sm86 sits next to the game, the
  search for `nvngx_dlss.dll`, `nvngx_dlssd.dll` and `nvngx_dlssg.dll` can take the copies in its `dlssg_sm86\`
  subfolders instead of the game's own. Fixed after this release; the fix ships in v0.3.7.
- **Mortal Shell II with dlssg_for_sm86 0.4.3-bugfix2 on an RTX 3060:** turning on ray tracing (Ray Reconstruction)
  resets the GPU. With dlssg_for_sm86 removed, ray tracing works with Retoque. Fixed after this release (Ray
  Reconstruction now goes to NGX directly when dlssg_for_sm86 is present); the fix ships in v0.3.7. Until then, use
  one or the other in that game.

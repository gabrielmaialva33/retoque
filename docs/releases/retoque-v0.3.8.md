# Retoque v0.3.8

Retoque brings DLSS Neural Rendering (NR), Lossless Scaling frame generation and Proton fixes to games through
OptiScaler, with a desktop app (Windows and Linux) that finds your games and installs, updates and removes Retoque
in each one after showing you exactly what will change.

This release reads Lossless Scaling 3.3, adds saved presets and a cheap way to strengthen NR, and gives synthesized
frame generation better motion around the HUD. It also says more: why frame generation is off, and when the NR edit
is too small to see. It carries the OptiScaler changes up to 2027-01-01.

**This exact version has not been played in any game yet.** The last OptiScaler changes, which rewrote FSR frame
generation's D3D12 path, passed the build and the automated tests only. If a game misbehaves, go back to v0.3.7 and
open an issue with `OptiScaler.log`.

## Assets

| File | What it is |
|---|---|
| `Retoque-Setup-0.3.8.exe` | **Windows: start here.** Installs the app for your user (Start menu, Desktop, Apps & features), or updates an installed v0.3.x |
| `retoque-app-0.3.8-windows-x64.zip` | The same Windows app as a portable archive (`retoque-app.exe` with the Retoque files it installs, licences and translations) |
| `retoque-app-0.3.8-linux-x64.tar.gz` | The Linux app and the `retoque` CLI with licences; Retoque's files come from the payload below. Built on Arch Linux: older distributions may need to build from source (`tools/app/README.md`) |
| `retoque-payload-0.3.8-x64.zip` | Retoque itself, as the app installs it: `OptiScaler.dll`, the NR forwarder, `RetoqueWindowHost.exe`, OptiScaler's support folder (XeSS and FidelityFX libraries), release `OptiScaler.ini`, licences, translations |
| `SHA256SUMS` | Checksums of the four files above |
| `Retoque-v0.3.8.zip` | The same Retoque files with the script installers (`install-windows.cmd`, `install-linux.sh`), built by CI |
| `Retoque-v0.3.8.zip.manifest.json` | CI's record of that zip: source commit, member hashes, host-test result |

Nothing from NVIDIA, Lossless Scaling or dlssg_for_sm86 is in these files (the app downloads those separately, when
you ask); `nvngx_dlssnr.dll` (the NR model) is never shipped.

## Start playing

**Windows.** Download `Retoque-Setup-0.3.8.exe` and run it. It installs the app, or updates an installed v0.3.x
through the app's own updater. Then pick a game and press **Update**. The setup is not signed: the first time, Windows
SmartScreen may say "Windows protected your PC"; choose **More info**, then **Run anyway**.

**Linux.** Extract the tarball and run `retoque-app`. From then on it is in your application menu.

## What changed

### Neural Rendering

- **Saved presets.** The full NR panel can save, load, rename and delete named sets of the settings that decide NR's
  picture and cost. Each one is a file in `nr-presets` beside OptiScaler, so it can be copied to another game.
- **Passes that repeat the change.** `Reapply=true` in `[DlssNr.PassN]` makes a pass repeat what the model just changed
  instead of running the model again, for a stronger effect at little cost. In an offline test at 640x360, two passes
  took 2.19 ms instead of 4.33 ms. Off by default; D3D12 and native Vulkan.
- **The menu says when the edit is too small to notice,** instead of only "running".
- **A game set below the screen's resolution** can now give NR its real motion and depth when its picture is
  stretched to the screen in the same shape. When size or shape is why they are refused, the menu says so.

### Frame generation

- **Lossless Scaling 3.3 is read.** The app takes LSFG 3.1 from an installed 3.3 instead of needing the ready package.
- **LSFG 4, experimental.** `[LSFG] Model=4` runs the new model from your own Lossless Scaling 3.3. Off by default.
- **Less smearing around the HUD with synthesized frame generation.** The scene next to a crosshair or HUD element gets
  its own motion instead of a mix with the still HUD: the motion error there falls by about 30% in the test scenes,
  for 0.014 ms at 3440x1440 on an RTX 4090.
- **The Frame Gen tab says why it is off:** no output yet, no upscaler running, the switch at Off, the game's own
  setting, or waiting for gameplay. It also says when only an input or only an output is picked.
- **DLSS-G counts are held to what the installed DLSS-G reports** when the RTX 40 unlock does not recognize its
  version, instead of passing on a count that could freeze the picture.
- **A low video memory warning from Streamline no longer counts as a failure.** It used to end the unlock for the
  session.

### Fixes

- **DLSS and Ray Reconstruction** no longer leave their creation settings in the game's own parameters.
- **Streamline** is loaded once even when two threads ask for it together.
- **Vulkan:** a game that recreates its device no longer keeps the old device's Anti-Lag function, and a hidden
  swapchain no longer takes the overlay.
- **Menu:** one rule decides which window shows it when a game has more than one; quick clicks are no longer lost in
  games whose input is polled.
- **Low latency, opt-in:** `[fakenvapi] SleepBeforeInput=true` waits before the game reads its input, for games that
  never call sleep. No latency was measured yet.

### From OptiScaler

- FG overlap (off by default), tracking of several active upscalers, better camera data for DLSS-G and reprojection,
  Vulkan and D3D11 interop performance, OptiSharpen texture strength, video memory leaks when switching the DLSS-G
  replacement, and custom providers that ask for the Vulkan extensions they need.
- FSR-FG, XeFG and DLSS-G read the distortion field of games that send one, and keep to the picture in letterboxed
  scenes.
- OptiScaler's own Streamline no longer gets mixed up with the game's, for DLSS-G output.
- A Vulkan device lost while the menu draws is reported to the game.
- **Frame generation in Vulkan games without Streamline** works from the game's upscaler: `FGInput=upscaler` with
  `FGOutput=fsrfg` and `Enabled=true` in `[FrameGen]`.
- Catmull-Rom, Lanczos2 and Kaiser scaling were removed. A setting that names one is mapped to a remaining filter.
- ASI plugins still load only when you ask; OptiScaler now loads them by default.

Decisions per commit: [2026-12-22](https://github.com/gabrielmaialva33/retoque/blob/retoque-v0.3.8/docs/linux-proton/upstream-20261222.md),
[2026-12-26](https://github.com/gabrielmaialva33/retoque/blob/retoque-v0.3.8/docs/linux-proton/upstream-20261226.md), [2026-12-28](https://github.com/gabrielmaialva33/retoque/blob/retoque-v0.3.8/docs/linux-proton/upstream-20261228.md),
[2026-12-29](https://github.com/gabrielmaialva33/retoque/blob/retoque-v0.3.8/docs/linux-proton/upstream-20261229.md), [2027-01-01](https://github.com/gabrielmaialva33/retoque/blob/retoque-v0.3.8/docs/linux-proton/upstream-20270101.md).

## Credits

Repeated passes and saved presets are **wilsjo2's**, read through **ShyVortex's** port. The sleep before input and
several fixes come from **janblade's** F5 fork, and others from **ShyVortex** and **A7mdwassa** (all GPL-3.0). The
DLSS-G count case was found in **dashdogy's** MFG-Unlocker.

## Validation

- **Not tested:** this version in any game, native Windows, and RTX 20/30 with dlssg_for_sm86.
- Field, Linux, **earlier development builds of this version**: Dying Light (D3D11, RTX 4090, 2026-12-26, about 13
  minutes) had no error in the log, LSFG 3.1 at 4x, and NR on 30,928 of 30,943 base frames. DOOM Eternal (Vulkan,
  2026-12-28) froze; see the known issues.
- Local, on the integrated code: the strict host tier, **185/185 PASS**, and five Wine suites on an RTX 4090
  (`dlssnr-loopback`, `dx11-scene-transport`, `fg-inputs-d3d12`, `fg-provider-d3d12`, `nr-effect-d3d12`).
- App: `cargo fmt --check`, `cargo clippy --workspace --all-targets -- -D warnings` and `cargo test --workspace`
  (**700 passed**, 0 failed, 7 ignored).
- CI runs the host tier again on the tagged commit before it builds the files. Its result and the hash of every DLL are
  in `Retoque-v0.3.8.zip.manifest.json`.

## Known issues

- LSFG 4, saved presets, repeated passes, the new motion around the HUD and the sleep before input have only been tested
  outside games so far.
- DOOM Eternal (Vulkan) froze in a session with frame generation and NR on. The cause is not known yet: leave frame
  generation off there.
- NR at present stands down while OptiScaler's Vulkan frame generation is on.
- With `FGInput=upscaler` the HUD can shimmer in generated frames. `[OptiFG] HUDFix=true` can help, and can crash some
  games.
- The RTX 30 option `[DLSSG] BelowAdaUnlock` is unchanged: off by default. Use dlssg_for_sm86 for frame generation on
  RTX 20/30.

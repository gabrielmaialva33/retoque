# Retoque v0.3.4

Retoque brings DLSS Neural Rendering (NR), Lossless Scaling frame generation and Proton fixes to games through
OptiScaler, with a desktop app (Windows and Linux) that finds your games and installs, updates and removes Retoque
in each one after showing you exactly what will change.

This release updates Retoque in games and the app, and keeps the Windows setup introduced in v0.3.3.

## Assets

| File | What it is |
|---|---|
| `Retoque-Setup-0.3.4.exe` | **Windows: start here.** Installs the app for your user (Start menu, Desktop, Apps & features), or updates an installed v0.3.x |
| `retoque-app-0.3.4-windows-x64.zip` | The same Windows app as a portable archive (`retoque-app.exe` with the Retoque files it installs, licences and translations) |
| `retoque-app-0.3.4-linux-x64.tar.gz` | The Linux app and the `retoque` CLI with licences; Retoque's files come from the payload below. Built on Arch Linux: needs glibc 2.43 or newer (older distributions: build from source, `tools/app/README.md`) |
| `retoque-payload-0.3.4-x64.zip` | Retoque itself, as the app installs it: `OptiScaler.dll`, the NR forwarder, `RetoqueWindowHost.exe`, OptiScaler's support folder (XeSS and FidelityFX libraries), release `OptiScaler.ini`, licences, translations |
| `SHA256SUMS` | Checksums of the four files above |
| `Retoque-v0.3.4.zip` | The same Retoque files with the script installers (`install-windows.cmd`, `install-linux.sh`), built by CI |
| `Retoque-v0.3.4.zip.manifest.json` | CI's record of that zip: source commit, member hashes, host-test result |

The DLLs are the ones CI built for `Retoque-v0.3.4.zip`, so every asset carries the same `OptiScaler.dll`. Nothing
from NVIDIA, Lossless Scaling or dlssg_for_sm86 is in these files; `nvngx_dlssnr.dll` (the NR model) is never shipped.

## Start playing

**Windows.** Download `Retoque-Setup-0.3.4.exe` and run it. It opens the app on one review:

- nothing installed yet: **Install Retoque on this computer** (no administrator rights; it goes to
  `%LOCALAPPDATA%\Programs\Retoque`), then it offers to open the installed app;
- an older v0.3.x installed: **Update the app**, which hands the update to your installed app's own updater (the
  same one its update button uses), then reopens it;
- this version or a newer one already installed: it says so and offers **Open Retoque**.

Then pick a game and press **Update**. The setup is not signed: the first time, Windows SmartScreen may say
"Windows protected your PC"; choose **More info**, then **Run anyway**. The portable zip still works as before.

**Linux.** Extract the tarball and run `retoque-app`.

## What changed

- **NR picture, flicker and memory.** New opt-in controls cover detail stability, light limiting, motion-vector
  de-jittering, interpass clamping and post-NR picture adjustments. `LeanBarriers` can batch equivalent barriers.
  `ReleaseWhenOff` can release the D3D12 NR generation after NR has been off under memory pressure. Comparison
  captures gain tone-mapped PNG previews beside the linear HDR pair, using Hill's ACES fit, and the NR panel can
  copy a redacted diagnostic report.
- **Frame generation.** The Ada MFG unlock handles providers remapped at the same address and can prefer the
  game's newer DLSS-G provider under Proton. Windows now warns when a real MFG unlocker is used with HAGS off.
  `HideTransientReflexStatus` keeps DLSS-G on through a passing Reflex mismatch for at most two seconds. Other
  fixes cover explicit FG off over forced dynamic MFG, DisableOTA with DLSS-G, live Vulkan count changes and
  Flip Meter's optional constant output rate.
- **Proton and Linux.** `LinuxCuModuleBridge` supplies missing NVAPI D3D12 CUDA-module calls on vkd3d-proton.
  LatencyFlex 2 joins the low-latency choices, with automatic selection where it fits and the driver's Reflex is
  unavailable. Vulkan overlay ownership survives two devices, stale owners and DXVK/vkd3d-proton hand-offs.
- **Crash and lifecycle fixes.** NGX CreateFeature writes output handles directly; Shutdown1 supplies the core's
  remaining-instance word. The D3D11 bridge is not wrapped twice. Hosted Streamline init/shutdown is serialized
  and failed owned sessions are cleaned up. Overlay locking avoids FG deactivation deadlocks, Vulkan device
  selection avoids stale instances and smaller foreign swapchains, and Unreal/XeSS hook discovery is hardened.
- **Upstream OptiScaler.** Three integrations bring 72 upstream commits: custom D3D11 providers and OptiSharpen,
  FSR4 INT8 clamping, XeSS UE and HUDFix fixes, DRED and Flip Meter updates, RDR2 Vulkan FG, hook serialization,
  LatencyFlex 2, NGX export and memory-release fixes, explicit FG queue ownership, and game-specific fixes.
- **App.** Third-party components come first from the separate `retoque-components` mirror as byte-identical,
  hash-checked copies, including the sm86 0.4.3 ray-reconstruction tree. The app offers the Ada MFG unlock on
  RTX 40 games with DLSS-G. The v0.3.3 setup flow is unchanged.

New defaults are conservative: `HideTransientReflexStatus` and `AdaPreferGameProvider` are on. `ReleaseWhenOff`,
`LinuxCuModuleBridge`, `LeanBarriers`, the new NR temporal/picture experiments, DRED and Flip Meter `TargetFps`
are off. `PassFeedback=1.0`, `LightLimiter=0`, all `Post*` adjustments=0, `DisableOTA=false` and
`AdaMfgUnlock=false`. `LowLatencyOutput=auto` selects LatencyFlex 2 only where appropriate.

## Validation

- Full strict host tier: **172/172 PASS** on upstream-merge commit `7032860d` and again on the final ports branch,
  including the Streamline, NGX, bridge and Vulkan-overlay cases. After the helper-header move, `nr-shutdown`,
  `fork-compat --mutations`, `upstream-review` and `check_docs` also passed.
- Local Release builds under Wine/MSVC passed. Their `OptiScaler.dll` SHA-256 values were
  `258f97769854873aedb0331d8d5e55b3da24d891c7c31725a472ed7c9c0c3235` (upstream merge) and
  `c174bdadb5d3ecae445aa1e58d77449068fdc7668cc3bae3c6f6c9daae4d56d4` (final ports tree). These are local
  validation binaries, **not the shipped CI binaries**.
- CI release workflow on the tagged commit `fac5eabb`: strict host tier **172/172 PASS**, Release build with
  MSBuild 18.12.3.55912, manifest `dirty=false`. Shipped binaries (from the CI build, the same in every asset):
  `OptiScaler.dll` `f81a4bf6a877cbe36631554d16530ae992367db2bb0f8961721a9b7c9d269d1a`,
  `nvngx.dll_dlssnr.dll` forwarder `534e892721dd62d2d5f8819beafe155ce101ccc2c55fab1fd8186bbec5ad8582`,
  `RetoqueWindowHost.exe` `ee7f6ac1603bf616acd7f51dabbffc1c011fd90c3a65ceee03a1c6fdf5abfa48`.
- `Retoque-Setup-0.3.4.exe` read back with the setup's own code: the bundle checks, the app's validator unpacks its
  43 files and stages them as an update to 0.3.4. `SHA256SUMS` matches the four app assets.
- Release-commit checks: `python3 tools/check_docs.py` passed 445 Markdown files and the catalog; the tooling
  suites passed **10/10**; app `cargo fmt --check`, `cargo clippy --workspace -- -D warnings` (Linux) and
  `cargo test --workspace` (**667 passed**, 0 failed) passed.
- No GPU, game, Proton or native-Windows runtime qualification was done for this release's new code. In particular,
  `HideTransientReflexStatus` and the capture preview curve were installed in The Witcher 3, but there is no
  in-game evidence for either yet. Host tests and a successful build do not prove image quality, performance or
  native D3D12 correctness.

## Known issues

- The setup and the app are not signed (SmartScreen warning on first run, see above).
- The app still labels Retoque files bundled with it "Local build" instead of 0.3.4; files downloaded from this
  release show the version.
- After a live passes switch the menu's model memory figure includes the copy kept from the one-pass run, and fewer
  extra passes may fit than after a restart.
- Runtime evidence is still needed for the new NR temporal/picture/memory paths, MFG and DLSS-G changes, LatencyFlex
  2 and Vulkan Flip Meter, NGX/Streamline init and shutdown, D3D11 bridge handling, and two-device overlay behavior.
  The Windows setup itself still has no Windows runtime validation.

Report problems in the issues.

This combines ideas and fixes from OptiScaler, Dagherbou, scottmudge, janblade, wilsjo2, ShyVortex, A7mdwassa,
kkyleeb21, williamstosh, jlrouzies-fr, BeliyG3, Skynizz, hhkbble, RenoDX and other contributors with this fork's
own work and regression tests. See the README credits and the included licences.

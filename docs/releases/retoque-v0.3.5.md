# Retoque v0.3.5

Retoque brings DLSS Neural Rendering (NR), Lossless Scaling frame generation and Proton fixes to games through
OptiScaler, with a desktop app (Windows and Linux) that finds your games and installs, updates and removes Retoque
in each one after showing you exactly what will change.

This release brings Retoque up to date with upstream OptiScaler (23 commits). The app can now download a ready LSFG
package, and offers dlssg_for_sm86 0.4.3-bugfix2 for RTX 20/30 cards.

## Assets

| File | What it is |
|---|---|
| `Retoque-Setup-0.3.5.exe` | **Windows: start here.** Installs the app for your user (Start menu, Desktop, Apps & features), or updates an installed v0.3.x |
| `retoque-app-0.3.5-windows-x64.zip` | The same Windows app as a portable archive (`retoque-app.exe` with the Retoque files it installs, licences and translations) |
| `retoque-app-0.3.5-linux-x64.tar.gz` | The Linux app and the `retoque` CLI with licences; Retoque's files come from the payload below. Built on Arch Linux: needs glibc 2.43 or newer (older distributions: build from source, `tools/app/README.md`) |
| `retoque-payload-0.3.5-x64.zip` | Retoque itself, as the app installs it: `OptiScaler.dll`, the NR forwarder, `RetoqueWindowHost.exe`, OptiScaler's support folder (XeSS and FidelityFX libraries), release `OptiScaler.ini`, licences, translations |
| `SHA256SUMS` | Checksums of the four files above |
| `Retoque-v0.3.5.zip` | The same Retoque files with the script installers (`install-windows.cmd`, `install-linux.sh`), built by CI |
| `Retoque-v0.3.5.zip.manifest.json` | CI's record of that zip: source commit, member hashes, host-test result |

The DLLs are the ones CI built for `Retoque-v0.3.5.zip`, so every asset carries the same `OptiScaler.dll`. Nothing
from NVIDIA, Lossless Scaling or dlssg_for_sm86 is in these files (the app downloads those separately, when you ask);
`nvngx_dlssnr.dll` (the NR model) is never shipped.

## Start playing

**Windows.** Download `Retoque-Setup-0.3.5.exe` and run it. It opens the app on one review:

- nothing installed yet: **Install Retoque on this computer** (no administrator rights; it goes to
  `%LOCALAPPDATA%\Programs\Retoque`), then it offers to open the installed app;
- an older v0.3.x installed: **Update the app**, which hands the update to your installed app's own updater (the
  same one its update button uses), then reopens it;
- this version or a newer one already installed: it says so and offers **Open Retoque**.

Then pick a game and press **Update**. The setup is not signed: the first time, Windows SmartScreen may say
"Windows protected your PC"; choose **More info**, then **Run anyway**. The portable zip still works as before.

**Linux.** Extract the tarball and run `retoque-app`.

## What changed

### In the app

- **LSFG without preparing the shaders yourself.** The LSFG card and one-click optimization offer a ready package
  (1.8 MB: `lsfg-vk.dll` and its converted shaders) from Retoque's separate component mirror. The app shows the
  address, size and SHA-256 and downloads only after you confirm. Lossless Scaling's own terms apply to those files.
  Once installed, the package is used before a local Lossless Scaling folder; preparing your own copy still works. If
  the package is later damaged, the app offers it again.
- **dlssg_for_sm86 0.4.3-bugfix2** (RTX 20/30 frame generation) is offered, and is preferred over a cached 0.4.3.
  Older Retoque versions refuse that version name and keep getting 0.4.3.
- The "Combo" NGX frame-generation replacement, which upstream removed, is gone from the settings.

### In games

Everything below comes from upstream OptiScaler, merged with Retoque's own NR, frame-generation and Proton behavior
kept. The
[integration record](https://github.com/gabrielmaialva33/retoque/blob/retoque-v0.3.5/docs/linux-proton/upstream-20261214.md)
lists every commit and how it was merged.

- **Present mode in D3D games.** On dxvk and vkd3d-proton (Proton, or their DLLs on Windows), the V-Sync settings now
  apply to the Vulkan swapchain those layers create, and can be switched in the menu. `VsyncThroughVulkan=false`
  goes back to setting V-Sync on the DXGI present.
- **Frame generation.** The NVIDIA NGX frame-generation replacements can be switched live. A custom DLSS-G DLL is
  recognized by its NGX entry points. DLSS-G output together with LatencyFlex 2 no longer runs at a low frame rate,
  and DLSS-G keeps the AMD extension device. The D3D11 bridge keeps the game's queue when the FG swapchain is created.
- **Streamline.** Call of Duty Black Ops 6 / Modern Warfare 4, Modern Warfare III, F1 24 and the Battlefield 6 beta
  keep the game's own Streamline plugins, because Streamline refuses newer ones there and DLSS and DLSS-G were lost.
- **ReShade.** DLSS, DLSS-G and ray reconstruction receive the real device and command list instead of ReShade's.
- **LatencyFlex 2 on Vulkan**, with optional statistics logging.
- **Reprojection** (off until turned on in the menu) follows the game's camera in third person and with a controller,
  works with the NGX frame-generation replacements, and has its own `[Reprojection]` settings.
- **OptiSharpen** has recalibrated models and a new one, B50-E1.

### Check your settings

- `OptiSharpenModel` was renumbered: `1` is now B50-E1 and `2` is Crisp. Before, `1` was Crisp, and `2` and `3` were
  the half-precision Natural and Crisp. If you had set it, choose the model again.
- The "Combo" NGX frame-generation replacement is gone. An `OptiScaler.ini` that still says `Combo` uses `Arturs`.
- `LatencyFlexMode` is now `LatencyFlex1Mode`; the old name is still read.
- Removed, and ignored if present: `ForceXeLL`, `ForceLatencyFlex`, `LoadCustomAmdxc64OnRdna2`, `DxgiBlacklist`, and
  the HUDFix `MakeDepthCopy` and `MakeMVCopy`. `[Libraries] NvapiPath`, which upstream also removed, stays: Retoque
  uses it for NR under Proton.

## Validation

- Full strict host tier: **172/172 PASS**, no skips, on the merged source.
- Release-commit checks: `python3 tools/check_docs.py` passed; the tooling suites passed **10/10**; app
  `cargo fmt --check`, `cargo clippy --workspace -- -D warnings` (Linux) and `cargo test --workspace` (**683 passed**,
  0 failed, 7 ignored) passed. The app's code also accepted the public LSFG package and the public sm86 catalog, and
  imported the real 0.4.3-bugfix2 archive.
- A local Release build under Wine/MSVC passed: `OptiScaler.dll` SHA-256
  `6b84403d170f1a2dbdb45d7355f859696d7e6a4d0f20095fb8f1e4774f9df8bd`. This is a local validation binary, **not the
  shipped CI binary**.
- CI release workflow on the tagged commit `fc9a15bc`: strict host tier **172/172 PASS**, Release build with
  MSBuild 18.12.3.55912, manifest `dirty=false`. Shipped binaries (from the CI build, the same in every asset):
  `OptiScaler.dll` `a3e8049c3bb957881b2dabd18d7641d8c7ef85e85a37e919098c0bb6a6d927c6`,
  `nvngx.dll_dlssnr.dll` forwarder `ddf13eaa51e7eab2e9c36f680a8a910b44fca445eeb81991ddbd0974229f1514`,
  `RetoqueWindowHost.exe` `50fff0f16e2d955da5e68dce531f239118d570abe5304e974e2297edf4cb1cc5`.
- `Retoque-Setup-0.3.5.exe` read back with the setup's own code: the bundle checks, the app's validator unpacks its
  43 files and stages them as an update to 0.3.5. `SHA256SUMS` matches the four app assets.
- No game, GPU, Proton or native-Windows run was done for this release's new code. Host tests and a successful build do
  not prove image quality, performance or native D3D12 correctness.

## Known issues

- The setup and the app are not signed (SmartScreen warning on first run, see above).
- The app still labels Retoque files bundled with it "Local build" instead of 0.3.5; files downloaded from this
  release show the version.
- After a live passes switch the menu's model memory figure includes the copy kept from the one-pass run, and fewer
  extra passes may fit than after a restart.
- Runtime evidence is still needed for this release's present-mode override, live NGX frame-generation switching,
  ReShade unwrapping, LatencyFlex 2 on Vulkan and reprojection, and for v0.3.4's NR temporal/picture/memory paths, MFG
  and DLSS-G changes, NGX/Streamline init and shutdown, D3D11 bridge handling and two-device overlay behavior. The
  Windows setup itself still has no Windows runtime validation.

Report problems in the issues.

This combines ideas and fixes from OptiScaler, Dagherbou, scottmudge, janblade, wilsjo2, ShyVortex, A7mdwassa,
kkyleeb21, williamstosh, jlrouzies-fr, BeliyG3, Skynizz, hhkbble, RenoDX and other contributors with this fork's
own work and regression tests. See the README credits and the included licences.

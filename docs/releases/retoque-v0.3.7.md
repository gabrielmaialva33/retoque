# Retoque v0.3.7

Retoque brings DLSS Neural Rendering (NR), Lossless Scaling frame generation and Proton fixes to games through
OptiScaler, with a desktop app (Windows and Linux) that finds your games and installs, updates and removes Retoque
in each one after showing you exactly what will change.

This release makes Retoque work together with dlssg_for_sm86 (DLSS frame generation on RTX 20/30): ray tracing with
Ray Reconstruction no longer resets the GPU, and NR keeps running after frame generation starts. It also checks the
GPU the game actually renders on before turning NR on, so hybrid laptops and multi-GPU systems are handled
correctly.

## Assets

| File | What it is |
|---|---|
| `Retoque-Setup-0.3.7.exe` | **Windows: start here.** Installs the app for your user (Start menu, Desktop, Apps & features), or updates an installed v0.3.x |
| `retoque-app-0.3.7-windows-x64.zip` | The same Windows app as a portable archive (`retoque-app.exe` with the Retoque files it installs, licences and translations) |
| `retoque-app-0.3.7-linux-x64.tar.gz` | The Linux app and the `retoque` CLI with licences; Retoque's files come from the payload below. Built on Arch Linux: needs glibc 2.43 or newer (older distributions: build from source, `tools/app/README.md`) |
| `retoque-payload-0.3.7-x64.zip` | Retoque itself, as the app installs it: `OptiScaler.dll`, the NR forwarder, `RetoqueWindowHost.exe`, OptiScaler's support folder (XeSS and FidelityFX libraries), release `OptiScaler.ini`, licences, translations |
| `SHA256SUMS` | Checksums of the four files above |
| `Retoque-v0.3.7.zip` | The same Retoque files with the script installers (`install-windows.cmd`, `install-linux.sh`), built by CI |
| `Retoque-v0.3.7.zip.manifest.json` | CI's record of that zip: source commit, member hashes, host-test result |

The DLLs are the ones CI built for `Retoque-v0.3.7.zip`, so every asset carries the same `OptiScaler.dll`. Nothing
from NVIDIA, Lossless Scaling or dlssg_for_sm86 is in these files (the app downloads those separately, when you ask);
`nvngx_dlssnr.dll` (the NR model) is never shipped.

## Start playing

**Windows.** Download `Retoque-Setup-0.3.7.exe` and run it. It installs the app, or updates an installed v0.3.x
through the app's own updater, or offers **Open Retoque** when this version is already there. Then pick a game and
press **Update**. The setup is not signed: the first time, Windows SmartScreen may say "Windows protected your PC";
choose **More info**, then **Run anyway**.

**Linux.** Extract the tarball and run `retoque-app`. From then on it is in your application menu.

## What changed

### With dlssg_for_sm86 (RTX 20/30 frame generation)

- **Ray tracing with Ray Reconstruction works.** With dlssg_for_sm86 active, Retoque now hands the game's Ray
  Reconstruction straight to NVIDIA's NGX instead of creating its own copy; the two together reset the GPU before.
  `[DLSSD] Sm86Passthrough=false` restores the old path.
- **NR keeps running when frame generation starts.** Ray Reconstruction and frame generation can get the same
  feature number from NGX; Retoque now tells them apart, so NR no longer stops when frame generation is created.
  The same fix applies to Vulkan.
- **Retoque no longer picks DLSS files from inside the `dlssg_sm86` folder** when it searches the game folder.
- **For NR after Ray Reconstruction,** set `[DlssNr] ApplyAfterRR=true`. The app now proposes it when it finds
  dlssg_for_sm86 and Ray Reconstruction in a game.
- **In the app,** a game's page names dlssg_for_sm86 and the proxy file it uses, and the app never offers a Retoque
  proxy name that would collide with it, including in **Optimize**.

### In games

- **NR checks the GPU that renders the game.** D3D12 and Vulkan now look at the adapter the game created its
  device on, not the first GPU in the system, and refuse cleanly on AMD, Intel or a non-RTX NVIDIA card. On hybrid
  desktops the NVIDIA driver version is read from the NVIDIA GPU. Under Proton, when the translation layers report
  different adapter IDs and there is exactly one NVIDIA GPU, that GPU is used.
- **D3D11:** when NR cannot use the adapter, the upscaler you picked stays in place, and the NR probe runs only on
  the game's adapter after the requirements pass. An old forwarder that lacks the probe export is now named in the
  log instead of failing silently.
- **Menu:** an adapter refusal is shown differently from a session failure, with the cost tier of each NR mode.
- **Overlay:** sensor readings stay on the selected GPU or are hidden, and HWiNFO model names such as
  `GPU [#0]: NVIDIA GeForce RTX 4090:` are matched without confusing similar models.
- **Window host:** checks that the monitor's GPU is an RTX card before starting capture.
- **GPU names:** a name ending in its RTX token, such as `NVIDIA TITAN RTX`, is recognized.

### In the app

- A launcher hint that points outside the game folder (`..\`) can no longer pick a wrong target.

## Validation

- Field, native Windows: RTX 3060, driver 621.14, Mortal Shell II with dlssg_for_sm86 0.4.3-bugfix2, ray tracing
  and Ray Reconstruction on, frame generation 4x, `ApplyAfterRR=true`, 2026-12-20: no driver faults and no crash;
  NR ran after Ray Reconstruction (about 1 of 4 presents) with zero model failures. Local Release builds of the
  same source, **not the shipped CI binary**.
- Field, Linux: RTX 4090, GE-Proton11-19, The Witcher 3 (D3D12), 2026-12-20: NR active after Ray Reconstruction
  with frame generation at about 3x and zero model failures; the adapter was accepted. Local Release build of the
  merged source, **not the shipped CI binary**.
- Full strict host tier: **178/178 PASS**, no skips, locally on the merged source and in the CI release workflow.
  App `cargo fmt --check`, `cargo clippy --workspace -- -D warnings` and `cargo test --workspace` (**692 passed**,
  0 failed, 7 ignored); `python3 tools/check_docs.py` passed.
- CI release workflow on the tagged commit `26750fbe`: strict host tier **178/178 PASS**, Release build with
  MSBuild 18.13.1.56102, manifest `dirty=false`. Shipped binaries (from the CI build, the same in every asset):
  `OptiScaler.dll` `62de18ef660d1117d65ad3a2a45a0f8f7918adc5a34d9da3f53630409d709d49`,
  `nvngx.dll_dlssnr.dll` forwarder `e58fd3069cd1099799329099a1ecc40b29a8ef1b4dfc63141ec9acb168d3cfd0`,
  `RetoqueWindowHost.exe` `797ce1d08ccf43cd1891390ae781e83dd531074ef4be729360e3a94b22deb534`.

## Known issues

- **Lossless Scaling's update of 2026-12-20 is not supported yet.** Its `lsfg-vk.dll` 3.3.0.0 carries a new set of
  162 shaders instead of the 99 of LSFG 3.1 that Retoque's frame generation reads. With that version installed,
  Retoque's Lossless Scaling frame generation does not start (the log says the shader cache is missing for the new
  `lsfg-vk.dll`); games run without it. Support for the new version is in progress.
- The RTX 30 option `[DLSSG] BelowAdaUnlock` from v0.3.6 is unchanged: off by default, and in the one test so far
  the driver still refused DLSS-G on an RTX 3060. Use dlssg_for_sm86 for frame generation on RTX 20/30.
- Six upstream OptiScaler commits (FG overlap, render size above display and smaller fixes) are not integrated yet.

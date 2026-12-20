# Installation

## Requirements

- An **NVIDIA RTX GPU**. The cost depends a lot on the architecture: `WorkingScale=auto` runs the model
  at full scale on RTX 40 and later, and at half scale on RTX 20 and 30.
- **`nvngx_dlssnr.dll`**, the Neural Rendering model. The app and game packages do not include it: import your own
  or confirm a separate community download when the desktop app offers one. NVIDIA's original **310.9.16** requires
  Blackwell; RTX 20/30/40 need a compatible build, and **Preset 2** selects the October weights (see the
  [model notes](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/model-310-9-16.md)). The older 310.8.2.0 is a community patch of
  310.8.0.0, which faults.
- In the app, **Components → Your models**: import the file, choose **Use in this game…** and confirm the settings
  change. The app keeps the file in its data folder and sets `[DlssNr] ModelFile` for the next launch. With
  `ModelFile=auto` you can instead put `nvngx_dlssnr.dll` beside the game executable or the proxy. The compatibility
  check does not prove the game loaded the model.
- **`nvngx.dll_dlssnr.dll`**, the forwarder, built by this project.
- A 64-bit Windows game, on Windows or on Linux with Proton, and a recent NVIDIA driver. Linux runs are documented
  on 615.78 and 620.73.04; no minimum driver has been established.
- The prebuilt Linux app requires glibc 2.43 or newer. On older distributions,
  [build the app from source](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/app/README.md#build-and-run).

Back up the game folder before installing and keep the original DLLs you replace.

## With the desktop app

Download the app from the [latest release](https://github.com/gabrielmaialva33/retoque/releases/latest): `Retoque-Setup-<version>.exe` on Windows (installs for your user, no administrator rights; SmartScreen may ask for **More info → Run anyway** because the setup is not signed), or `retoque-app-<version>-linux-x64.tar.gz` on Linux (extract and run `retoque-app`). 

1. Close the game. The Windows setup includes Retoque's game files. On Linux, if the files are missing, click
   **Retoque files** at the bottom of the window, choose **Download release…** and confirm, or select a local folder.
2. Select the game and click **Install and optimize…**. If offered, review the optional community model download
   separately. Check that Neural Rendering is enabled in the install plan, then confirm.
3. If you still need a model, see [Requirements](#requirements). On Proton, follow the launcher instructions on
   **Overview**. Start the game and press **Home** with the release INI, or your existing menu key if you kept your INI.

The app and the script installers record changes in `.retoque/receipt.txt` and keep backups in `.retoque/backup/`;
uninstall preserves later edits. See [The desktop app](The-desktop-app).

## RT and Ray Reconstruction with sm86

For RTX 20/30 with DLSS-G or Ray Reconstruction:

1. Install **dlssg_for_sm86 0.4.3-bugfix2** with its own `version.dll` or `winmm.dll`, and Retoque on `dxgi.dll`.
   The app will not let you choose the same proxy for both.
2. Set `[DlssNr] ApplyAfterRR=true` to run NR over RR's denoised output; without it, NR leaves that output alone.
   The native RR passthrough lets RT/RR work with sm86, and NR keeps running while sm86 generates frames at 2x–4x.
3. To restore the old wrapper path, set `[DLSSD] Sm86Passthrough=false`.

Field evidence, not a general compatibility claim: **RTX 3060, driver 621.14, Mortal Shell II, 2026-12-20**.
No driver faults; NR ran on **1 of 4 presents at 4x FG**. Other games and GPUs still need their own validation.

## With the script installers

<details open>
<summary><b>Linux (Proton)</b></summary>

1. Extract the release zip into a separate folder, close the game, then run `bash install-linux.sh` there.
2. Enter the game's executable folder and proxy name. Accept the NR prompt to set `[DlssNr] Enabled=true`.
   Existing keys are replaced in place; a preserved user ini is backed up for uninstall.
3. Supply your own `nvngx_dlssnr.dll` beside the game. The installer copies the driver's Wine `_nvngx.dll`
   from standard NVIDIA locations; `--no-nvngx` opts out. If it is missing, the installer tells you.
   Run the installer again after a driver update to refresh a copy it previously installed.
4. For `dxgi.dll`, use Steam launch options `WINEDLLOVERRIDES="dxgi=n,b" %command%`.

Command-line install: `bash install-linux.sh --enable-nr "/path/to/game/bin64" dxgi.dll`.
Preview with `--dry-run`; undo with `bash install-linux.sh --uninstall "/path/to/game/bin64"`.
The installer refuses running games, unknown conflicting files and a second OptiScaler proxy. Use
`--keep-reshade` to keep ReShade, or `--replace-foreign` only after checking the named conflict.
Replaced files are recorded under `.retoque/backup/`; uninstall restores them and leaves subsequent user edits alone.

</details>

<details>
<summary><b>Windows</b></summary>

From a release zip:

1. Extract the zip anywhere, close the game, and double-click `install-windows.cmd`. Give it the folder that
   holds the game's executable (drag it into the window) and pick Install, Uninstall or a dry run.
   - It installs `OptiScaler.dll` as `dxgi.dll` (or the name you give), the forwarder and the `OptiScaler\`
     folder, and `OptiScaler.ini` only if the game has none.
   - It refuses while the game is running, when a file in the way is not OptiScaler's (ReShade, another mod),
     and when another proxy name there already holds OptiScaler. The message names the command-line flag that
     overrides each one (`-KeepReShade`, `-ReplaceForeign`, `-AllowSecondProxy`).
   - Whatever it replaces goes to `.retoque\backup\` in the game folder, and Uninstall puts it back.
   - It never ships, copies or removes `nvngx_dlssnr.dll`; put your own beside the game's executable.
2. Answer **yes** to **Turn Neural Rendering on?**, or pass `-EnableNR` on the command line. The existing
   `[DlssNr] Enabled` line is replaced in place; uninstall restores a preserved ini that the installer edited.

By hand instead:

1. Copy `OptiScaler.dll`, `OptiScaler.ini`, `nvngx.dll_dlssnr.dll` and your `nvngx_dlssnr.dll` beside
   the game's executable.
2. Rename `OptiScaler.dll` to one proxy name, such as `dxgi.dll` or `winmm.dll`. To use `setup_windows.bat`
   instead, copy it from the script ZIP into the same folder first.
3. Turn the module on in `OptiScaler.ini` (see [Using Retoque](Using-Retoque)). A manual install has no receipt:
   restore your own backups to undo it.

</details>

> [!CAUTION]
> Keep **one OptiScaler proxy** per game folder. When sm86 is present, it must use a different proxy name; see [Known issues](Known-issues).

**Home** opens the menu with the release's ini. A preserved ini keeps your existing menu key (the repository
fallback is Insert). **F7 only toggles NR if you set `[DlssNr] ToggleKey=0x76`**; no toggle is bound by default.

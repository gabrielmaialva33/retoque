# Assemble a release zip. Run: pwsh tools/package_release.ps1 [-Version <tag>] [-SkipBuild]
#
# Stage only the listed files and directories. Build output can include stale DLLs and debug artifacts.
# Ship Retoque's forwarder, never NVIDIA's nvngx_dlssnr.dll. The user supplies the model per game.

param(
    [string]$Version = "retoque-v0.3.6",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"

# Package this checkout's build output even when several worktrees exist.
$root = Split-Path -Parent (Split-Path -Parent $PSCommandPath)   # this script lives in tools/
$msb = "C:/Program Files/Microsoft Visual Studio/2022/Community/MSBuild/Current/Bin/MSBuild.exe"
if ($Version -notmatch '^retoque-v[0-9]+\.[0-9]+\.[0-9]+(?:-[A-Za-z0-9][A-Za-z0-9.-]*)?$') {
    throw 'Version must be a retoque-vX.Y.Z tag (optionally with a prerelease suffix)'
}
$stage = "$root/release/$Version"
$zip = "$root/release/Retoque-$($Version.Substring('retoque-'.Length)).zip"   # retoque-v0.3.6 -> Retoque-v0.3.6.zip

if (-not $SkipBuild) {
    foreach ($proj in @("$root/retoque/dlssnr/forwarder/dlssnr_forwarder.vcxproj", "$root/OptiScaler.sln")) {
        $out = & $msb $proj /p:Configuration=Release /p:Platform=x64 /v:minimal /m 2>&1
        if ($LASTEXITCODE -ne 0) { throw "MSBuild failed: $proj ($LASTEXITCODE)" }
        $err = $out | Select-String "error "
        if ($err) { Write-Host "FAILED: $proj"; $err | Select-Object -First 6; exit 1 }
    }
    Write-Host "built"
}

$src = "$root/x64/Release/a"

# Prefer the standalone forwarder build; a solution-only build may have only the shared output.
# Check exports in either location.
$forwarder = "$root/retoque/dlssnr/forwarder/x64/Release/a/nvngx.dll_dlssnr.dll"

if (-not (Test-Path $forwarder)) {
    $forwarder = "$root/x64/Release/a/nvngx.dll_dlssnr.dll"
    Write-Host "forwarder: using the shared build output ($forwarder)"
}

# Export names do not encode argument lists. Require the ABI marker here; the loader checks its
# value against kDlssNrForwarderAbi before calling into the forwarder.
$exports = @("dlssnr_call_create", "dlssnr_call_evaluate", "dlssnr_call_set_extras", "dlssnr_abi_version")
$bytes = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($forwarder))
$missing = @($exports | Where-Object { $bytes.IndexOf($_) -lt 0 })

if ($missing.Count -gt 0) {
    Write-Host "STALE forwarder: missing $($missing -join ', ')"
    exit 1
}

if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stage | Out-Null

# Files, then folders. Anything not named here does not ship.
$files = @(
    "OptiScaler.dll",
    "OptiScaler.ini",
    "setup_windows.bat",
    "setup_linux.sh"
)

foreach ($f in $files) {
    if (Test-Path "$src/$f") { Copy-Item "$src/$f" "$stage/$f" -Force }
    else { throw "missing from build output: $f" }
}

foreach ($d in @("Licenses", "OptiScaler")) {
    Copy-Item "$src/$d" "$stage/$d" -Recurse -Force
}

Copy-Item $forwarder "$stage/nvngx.dll_dlssnr.dll" -Force

# The app needs the standalone capture host; the script installers never copy it into a game.
$windowHost = "$root/x64/Release/window_host/RetoqueWindowHost.exe"
if (-not (Test-Path $windowHost)) {
    Write-Host "REFUSING: $windowHost is missing; NR on any window would ship broken"
    exit 1
}
Copy-Item $windowHost "$stage/RetoqueWindowHost.exe" -Force

# The Windows installer ships beside the DLLs it installs (tools/README.md). It is source, not build output,
# so it comes from tools/ as checked out, and a release without it is refused rather than shipped. The .cmd
# is written with CRLF whatever the checkout's line ends: cmd.exe can miss a label in a batch file with LF.
foreach ($f in @("install-windows.ps1", "install-windows.cmd")) {
    $from = "$root/tools/$f"
    if (-not (Test-Path $from)) {
        Write-Host "REFUSING: tools/$f is missing; the release would ship without its installer"
        exit 1
    }
    if ($f -like "*.cmd") {
        $text = [System.IO.File]::ReadAllText($from) -replace "`r?`n", "`r`n"
        [System.IO.File]::WriteAllText("$stage/$f", $text, [System.Text.Encoding]::ASCII)
    } else {
        Copy-Item $from "$stage/$f" -Force
    }
}

# Shell scripts ship with LF, including from a Windows checkout.
foreach ($f in @("install-linux.sh", "deploy-to-game.sh")) {
    $text = [IO.File]::ReadAllText("$root/tools/$f").Replace("`r`n", "`n")
    [IO.File]::WriteAllText("$stage/$f", $text, (New-Object Text.UTF8Encoding($false)))
}
Copy-Item "$root/README.md" "$stage/README.md" -Force
if (-not (Test-Path "$stage/Licenses/RenoDX_ATTRIBUTION.txt")) {
    throw 'REFUSING: RenoDX attribution is missing'
}
# Check the documented ModelFile patterns (nvngx_dlssnr*.dll and DlssNrModels) inside support folders too.
if (Get-ChildItem $stage -Recurse -File | Where-Object {
        $_.Name -ilike 'nvngx_dlssnr*.dll' -or ($_.FullName.Replace('\', '/').Split('/') -icontains 'DlssNrModels') }) {
    throw 'REFUSING: NVIDIA model must never ship'
}

# Optional dictionaries are source assets, not build-output discoveries. Keep them inactive:
# the loader only reads OptiScaler.lang immediately beside the DLL, never this subdirectory.
$translationStage = "$stage/translations/optional"
New-Item -ItemType Directory -Force -Path $translationStage | Out-Null
# A fixed list of packs, so a stray .lang in the source tree never ships.
foreach ($pack in @('pt-BR', 'de', 'es', 'fr', 'ja', 'ko', 'pl', 'ru', 'zh-CN')) {
    Copy-Item "$root/retoque/translations/optional/$pack.lang" "$translationStage/$pack.lang" -Force
}
Copy-Item "$root/retoque/translations/README.md" "$stage/translations/README.md" -Force
if (Test-Path "$stage/OptiScaler.lang") {
    throw "REFUSING: an active localization dictionary must not ship beside the DLL"
}


# Enable file logging only in the staged ini. Info captures startup refusals without the cost of
# synchronous Trace logging used for crash reports.
$iniPath = "$stage/OptiScaler.ini"
$ini = Get-Content $iniPath -Raw
$ini = $ini -replace '(?m)^LogToFile=auto', 'LogToFile=true'
$ini = $ini -replace '(?m)^LogLevel=auto', 'LogLevel=2'
# The release quick start uses Home; preserve the source/default user's configuration elsewhere.
$ini = $ini -replace '(?m)^ShortcutKey=auto', 'ShortcutKey=0x24'
Set-Content $iniPath $ini -Encoding utf8 -NoNewline

$check = Select-String -Path $iniPath -Pattern '^LogToFile=|^LogLevel=' | ForEach-Object { $_.Line }
Write-Host "log settings: $($check -join ', ')"

# Support directories can contain linker output, symbols or obsolete latewarp files.
Get-ChildItem $stage -Recurse -Include *.exp, *.lib, *.pdb, *.ilk, *latewarp* | Remove-Item -Force

# Multiple sections use Enabled. Check the whole staged ini so a broad edit cannot activate unrelated features.
$on = Select-String -Path "$stage/OptiScaler.ini" -Pattern '^\s*Enabled\s*=\s*true\s*(?:[;#].*)?$'

if ($on) {
    Write-Host "REFUSING: the packaged ini has features switched on:"
    $on | ForEach-Object { "  line $($_.LineNumber): $($_.Line)" }
    exit 1
}

Write-Host "ini verified: nothing switched on by default"

if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path "$stage/*" -DestinationPath $zip -CompressionLevel Optimal

Write-Host ""
Write-Host "staged at $stage"
Get-ChildItem $stage | ForEach-Object { "  {0,-42} {1,10:N0}" -f $_.Name, $_.Length }
Write-Host ""
Write-Host ("zip: {0}  ({1:N1} MB)" -f $zip, ((Get-Item $zip).Length / 1MB))

#requires -Version 5.1
# Run locally from a dedicated Retoque folder, never a game's folder.
[CmdletBinding()]
param(
    [ValidateRange(1, 300)][int]$Seconds = 20,
    [string]$ModelFile
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ($env:OS -ne 'Windows_NT') { throw 'Run on an interactive native Windows desktop.' }
$root = (Get-Location -PSProvider FileSystem).ProviderPath
$output = Join-Path $root ("window-test-" + [guid]::NewGuid().ToString('N'))
$evidence = Join-Path $output 'evidence'
$null = New-Item -ItemType Directory -Path $output
$null = New-Item -ItemType Directory -Path $evidence
$payload = @('RetoqueWindowHost.exe', 'OptiScaler.dll', 'nvngx.dll_dlssnr.dll')
$model = 'auto'
if (!$ModelFile -and (Test-Path -LiteralPath (Join-Path $root 'nvngx_dlssnr.dll') -PathType Leaf)) {
    $ModelFile = Join-Path $root 'nvngx_dlssnr.dll'
}
if ($ModelFile) {
    $item = Get-Item -LiteralPath $ModelFile
    if ($item -isnot [System.IO.FileInfo] -or $item.FullName -match '[\r\n]') {
        throw 'ModelFile must name your own local NR model file.'
    }
    $model = $item.FullName
}

# Never inherit an installation's INI, external log path, plugins or update settings.
$ini = @"
[DlssNr]
Enabled=true
HookMethod=2
RequireDlss=false
ApplyModel=true
ModelFile=$model
WorkingScale=0.50
[Menu]
OverlayMenu=false
[FrameGen]
FGInput=nofg
FGOutput=nofg
[Vulkan]
SkipHooks=true
[Hotfix]
CheckForUpdate=false
[Log]
LogToFile=true
LogLevel=2
SingleFile=true
LogFileName=OptiScaler.log
"@

$hashes = [ordered]@{}
foreach ($name in ($payload + 'retoque-app.exe')) {
    $path = Join-Path $root $name
    $hashes[$name] = if (Test-Path -LiteralPath $path -PathType Leaf) {
        (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
    } else { $null }
}
$os = Get-CimInstance Win32_OperatingSystem
$gpus = @(Get-CimInstance Win32_VideoController | Select-Object Name, DriverVersion)
$metadata = [ordered]@{
    schema = 1
    started_utc = [DateTime]::UtcNow.ToString('o')
    windows_version = $os.Version
    windows_build = $os.BuildNumber
    gpus = $gpus
    sha256 = $hashes
    model_supplied = ($model -ne 'auto')
    seconds = $Seconds
    runs = @()
}

function Invoke-WindowTest([string]$Mode) {
    $work = Join-Path $output $Mode
    $prefix = Join-Path $evidence $Mode
    $null = New-Item -ItemType Directory -Path $work
    foreach ($name in $payload) {
        Copy-Item -LiteralPath (Join-Path $root $name) -Destination $work
        if ((Get-FileHash -LiteralPath (Join-Path $work $name) -Algorithm SHA256).Hash -ne $hashes[$name]) {
            throw "Payload changed during staging: $name"
        }
    }
    [IO.File]::WriteAllText((Join-Path $work 'OptiScaler.ini'), $ini)
    $proc = [Diagnostics.Process]::new()
    $info = $proc.StartInfo
    $info.FileName = Join-Path $work 'RetoqueWindowHost.exe'
    $info.WorkingDirectory = $work
    $info.Arguments = "--self-test $Seconds --report report.json"
    if ($Mode -eq 'overlay') { $info.Arguments += ' --overlay' }
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.EnvironmentVariables['TEMP'] = $work
    $info.EnvironmentVariables['TMP'] = $work
    $stdout = [IO.File]::Create("$prefix.jsonl")
    $stderr = [IO.File]::Create("$prefix.stderr.log")
    try {
        if (!$proc.Start()) { throw 'Host did not start.' }
        $outTask = $proc.StandardOutput.BaseStream.CopyToAsync($stdout)
        $errTask = $proc.StandardError.BaseStream.CopyToAsync($stderr)
        if (!$proc.WaitForExit(($Seconds + 90) * 1000)) {
            $proc.Kill() # Only this invocation's process, never by name.
            $null = $proc.WaitForExit(5000)
            throw 'Host exceeded duration plus 90 seconds.'
        }
        if (!$outTask.Wait(5000) -or !$errTask.Wait(5000)) { throw 'Log drain timed out.' }
        $exitCode = $proc.ExitCode
    } finally {
        $stdout.Dispose()
        $stderr.Dispose()
        $proc.Dispose()
        foreach ($leaf in @('report.json', 'OptiScaler.log')) {
            $file = Join-Path $work $leaf
            if (Test-Path -LiteralPath $file -PathType Leaf) {
                Copy-Item -LiteralPath $file -Destination "$prefix.$leaf"
            }
        }
    }
    $report = Get-Content -LiteralPath "$prefix.report.json" -Raw -Encoding UTF8 | ConvertFrom-Json
    $codes = @{ pass = 0; degraded = 8; fail = 1 }
    if ($report.schema -ne 1 -or $report.event -ne 'self-test' -or $report.output -ne $Mode -or
        $report.exit -ne $exitCode -or $codes[$report.result] -ne $exitCode) {
        throw "Missing or inconsistent self-test result (process exit $exitCode)."
    }
    return [ordered]@{ mode = $Mode; exit = $exitCode; result = $report.result; reason = $report.reason }
}

foreach ($mode in @('preview', 'overlay')) {
    Write-Host "Running $mode for $Seconds seconds..."
    try {
        $run = Invoke-WindowTest $mode
    } catch {
        $run = [ordered]@{ mode = $mode; result = 'fail'; reason = $_.Exception.Message }
    }
    $metadata.runs += $run
    Write-Host "$mode : $($run.result) ($($run.reason))"
}
$metadata | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $evidence 'manifest.json') -Encoding UTF8
# Only the evidence allowlist goes into the archive. No staged binaries, model, INI or other folder contents.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = Join-Path $output 'window-test.zip'
[IO.Compression.ZipFile]::CreateFromDirectory($evidence, $zip)
Write-Host "Review logs for personal paths before sharing: $zip"
if ($metadata.runs.result -contains 'fail') { exit 1 }
if ($metadata.runs.result -contains 'degraded') { exit 8 }
exit 0

param(
    [switch]$NoRelaunch,
    [int]$TimeoutSeconds = 180
)

# Installs the latest local build elevated and verifies hash == installed + running PID.
# Never use `Start-Process -Verb RunAs -Wait` with `--relaunch`: setup launches the app as
# a child and -Wait keeps the PowerShell shell hung until the app is closed.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$buildExe = Join-Path $root 'build\LightMusic.exe'
if (-not (Test-Path $buildExe)) { throw "Build output missing: $buildExe" }
$versionHeader = Get-Content (Join-Path $root 'src\app_version.h') -Raw
if ($versionHeader -notmatch 'LIGHTMUSIC_VERSION_ANSI\s+"([^"]+)"') { throw 'Could not read version from app_version.h' }
$version = $Matches[1]
$distSetup = Join-Path $root "dist\LightMusic-v$version-win64-setup.exe"
$setup = if (Test-Path $distSetup) { $distSetup } else { Join-Path $root 'build\LightMusicSetup.exe' }
if (-not (Test-Path $setup)) { throw "Setup output missing: $setup" }
$buildHash = (Get-FileHash $buildExe -Algorithm SHA256).Hash.ToUpperInvariant()
$installedExe = Join-Path $env:ProgramFiles 'LightMusic\LightMusic.exe'

Write-Host "Stopping LightMusic if running"
Get-Process LightMusic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 300

$argsList = @('--unattended', '--no-shortcuts', '--no-assoc')
if (-not $NoRelaunch) { $argsList += '--relaunch' }
Write-Host "Launching elevated setup: $setup $($argsList -join ' ')"
try {
    Start-Process -FilePath $setup -ArgumentList $argsList -Verb RunAs | Out-Null
} catch {
    throw "Elevation/setup launch failed: $($_.Exception.Message)"
}

$deadline = (Get-Date).AddSeconds($TimeoutSeconds)
$installedHash = ''
$pidValue = 0
while ((Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 500
    if (-not (Test-Path $installedExe)) { continue }
    try { $installedHash = (Get-FileHash $installedExe -Algorithm SHA256).Hash.ToUpperInvariant() } catch { continue }
    if ($installedHash -ne $buildHash) { continue }
    $proc = Get-Process LightMusic -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $installedExe } | Select-Object -First 1
    if ($NoRelaunch -or $proc) {
        $pidValue = if ($proc) { $proc.Id } else { 0 }
        Write-Host "build=$buildHash"
        Write-Host "installed=$installedHash"
        Write-Host "match=True"
        # Verify the shell integration files were synced next to the installed exe.
        $installedDir = Join-Path $env:ProgramFiles 'LightMusic'
        foreach ($pair in @(
            @((Join-Path $root 'build\lmshellext.dll'), (Join-Path $installedDir 'lmshellext.dll')),
            @((Join-Path $root 'build\LightMusic.identity.msix'), (Join-Path $installedDir 'LightMusic.identity.msix'))
        )) {
            $src = $pair[0]; $dst = $pair[1]
            if (Test-Path $src) {
                if (-not (Test-Path $dst)) { throw "Shell file missing next to installed exe: $dst" }
                $sh = (Get-FileHash $src -Algorithm SHA256).Hash.ToUpperInvariant()
                $dh = (Get-FileHash $dst -Algorithm SHA256).Hash.ToUpperInvariant()
                if ($sh -ne $dh) { throw "Shell file hash mismatch: $dst" }
            }
        }
        if ($NoRelaunch) { Write-Host 'relaunch=skipped' } else { Write-Host "pid=$pidValue path=$installedExe" }
        exit 0
    }
}
throw "Install did not complete within ${TimeoutSeconds}s (installed hash='$installedHash', expected='$buildHash'). UAC may have been denied or setup failed."

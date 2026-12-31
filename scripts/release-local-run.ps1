# LightMusic only: production build/package, install, SHA-256 verification, and installed-app relaunch.
param(
    [switch]$NoLaunch,
    [int]$TimeoutSeconds = 120
)

$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$Repo = 'LightMusic'
$ProgramFilesDir = [Environment]::GetFolderPath('ProgramFiles')

$App = @{ Exe = 'LightMusic.exe'; Process = @('LightMusic'); InstallDir = (Join-Path $ProgramFilesDir 'LightMusic') }

$BuildExe = Join-Path $Root (Join-Path 'build' $App.Exe)
$InstalledExe = Join-Path $App.InstallDir $App.Exe

function Stop-InstalledApp {
    foreach ($Name in $App.Process) {
        foreach ($Process in @(Get-Process -Name $Name -ErrorAction SilentlyContinue)) {
            Write-Host "Closing $Name (PID $($Process.Id)) before installing the new build..."
            try { if ($Process.MainWindowHandle -ne 0) { [void]$Process.CloseMainWindow() } } catch {}
            try { Wait-Process -Id $Process.Id -Timeout 8 -ErrorAction Stop } catch {
                if (Get-Process -Id $Process.Id -ErrorAction SilentlyContinue) {
                    Stop-Process -Id $Process.Id -Force -ErrorAction Stop
                }
            }
        }
    }
}

Stop-InstalledApp
Write-Host "[$Repo] Production release build, install, verify, and run"
$ReleaseScript = Join-Path $Root 'scripts\release-local.ps1'
if (-not (Test-Path $ReleaseScript)) { throw "Release script missing: $ReleaseScript" }
& $ReleaseScript

if (-not (Test-Path $BuildExe)) { throw "Production build output missing: $BuildExe" }

$InstallScript = Join-Path $Root 'scripts\install-local.ps1'
$InstallArgs = if ($NoLaunch) { @('-NoRelaunch', '-TimeoutSeconds', "$TimeoutSeconds") } else { @('-TimeoutSeconds', "$TimeoutSeconds") }
& $InstallScript @InstallArgs
$ExpectedHash = (Get-FileHash $BuildExe -Algorithm SHA256).Hash
$Deadline = (Get-Date).AddSeconds($TimeoutSeconds)
$InstalledHash = ''
while ((Get-Date) -lt $Deadline) {
    if (Test-Path $InstalledExe) {
        try { $InstalledHash = (Get-FileHash $InstalledExe -Algorithm SHA256).Hash } catch { $InstalledHash = '' }
        if ($InstalledHash -eq $ExpectedHash) { break }
    }
    Start-Sleep -Milliseconds 500
}
if ($InstalledHash -ne $ExpectedHash) {
    throw "Installed build verification failed. Expected $ExpectedHash; found '$InstalledHash' at $InstalledExe."
}
Write-Host "Installed copy matches production build: $InstalledExe ($InstalledHash)"

if (-not $NoLaunch) {
    $AlreadyRunning = @(Get-Process -Name ([IO.Path]::GetFileNameWithoutExtension($App.Exe)) -ErrorAction SilentlyContinue |
        Where-Object { try { [IO.Path]::GetFullPath($_.Path) -ieq [IO.Path]::GetFullPath($InstalledExe) } catch { $false } })
    if ($AlreadyRunning.Count -eq 0) {
        $LaunchArgs = @{}
        if ($App.AppArgs) { $LaunchArgs.ArgumentList = $App.AppArgs }
        $Launched = Start-Process -FilePath $InstalledExe @LaunchArgs -PassThru
        Write-Host "Started installed $Repo (PID $($Launched.Id)): $InstalledExe"
    } else {
        Write-Host "Installed $Repo is already running (PID $($AlreadyRunning[0].Id)): $InstalledExe"
    }
} else {
    Write-Host 'Install verified; launch skipped.'
}
if ($NoLaunch) {
    Write-Host "DONE: $Repo installed and verified; launch skipped."
} else {
    Write-Host "DONE: $Repo installed and verified; app left running. Script finished."
}
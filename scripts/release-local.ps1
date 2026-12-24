param(
    [string]$BackupDir = ""
)

$ErrorActionPreference = "Stop"

$Root = Split-Path $PSScriptRoot -Parent
$VersionHeader = Get-Content (Join-Path $Root "src\app_version.h") -Raw
if ($VersionHeader -notmatch 'LIGHTMUSIC_VERSION_ANSI\s+"([^"]+)"') {
    throw "Could not read LIGHTMUSIC_VERSION_ANSI from app_version.h"
}
$Version = $Matches[1]
Write-Output "LightMusic ${Version}: build + test + package"

function Log-Step([string]$Message) {
    Write-Host "[release $(Get-Date -Format HH:mm:ss)] $Message"
}

# app_version.h is the single source of truth; keep the manifest identity in
# sync at release time so it never drifts and blocks a tag build.
$ManifestPath = Join-Path $Root "src\app.manifest"
$Manifest = Get-Content $ManifestPath -Raw
$ManifestUpdated = [regex]::Replace(
    $Manifest,
    '(assemblyIdentity[^>]*?version=")[^"]+(")',
    '${1}' + $Version + '.0${2}')
if ($ManifestUpdated -ne $Manifest) {
    [System.IO.File]::WriteAllText($ManifestPath, $ManifestUpdated, (New-Object System.Text.UTF8Encoding($false)))
    Log-Step "Synced app.manifest version to $Version.0"
}

Log-Step "Stopping LightMusic if running"
Get-Process LightMusic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 300

$BuildLog = Join-Path $env:TEMP "LightMusic-release-$Version-build.log"
Log-Step "Building (full log: $BuildLog)"
& (Join-Path $Root 'scripts\build.bat') 2>&1 | Tee-Object -FilePath $BuildLog
$BuildExit = $LASTEXITCODE
if ($BuildExit -ne 0) { throw "Build failed with exit code $BuildExit (see $BuildLog)" }
Log-Step "Build OK"

Log-Step "Staging portable package"
$Stage = Join-Path $env:TEMP "LightMusic-release-$Version"
if (Test-Path $Stage) { Remove-Item $Stage -Recurse -Force }
foreach ($Dir in @("scripts", "resources", "docs\screenshots", "src", "third_party")) {
    New-Item -ItemType Directory -Force -Path (Join-Path $Stage $Dir) | Out-Null
}
Copy-Item (Join-Path $Root "build\LightMusic.exe") $Stage
Copy-Item (Join-Path $Root "scripts\*") (Join-Path $Stage "scripts")
Copy-Item (Join-Path $Root "resources\*") (Join-Path $Stage "resources") -Recurse
if (Test-Path (Join-Path $Root "docs\screenshots")) {
    Copy-Item (Join-Path $Root "docs\screenshots\*") (Join-Path $Stage "docs\screenshots")
}
Copy-Item (Join-Path $Root "src\*") (Join-Path $Stage "src") -Recurse
Copy-Item (Join-Path $Root "third_party\*") (Join-Path $Stage "third_party") -Recurse
Get-ChildItem (Join-Path $Stage "third_party") -Filter "*.o" -Recurse -ErrorAction SilentlyContinue |
    Remove-Item -Force -ErrorAction SilentlyContinue
Copy-Item (Join-Path $Root "README.md"), (Join-Path $Root "LICENSE") $Stage

Log-Step "Creating zip"
$OutDir = if ($BackupDir) { $BackupDir } else { Join-Path $Root "dist" }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$Zip = Join-Path $OutDir "LightMusic-v$Version-win64.zip"
if (Test-Path $Zip) { Remove-Item $Zip -Force }
$hasTar = Get-Command tar.exe -ErrorAction SilentlyContinue
if ($hasTar) {
    & tar.exe -a -cf $Zip -C $Stage .
    if ($LASTEXITCODE -ne 0) { throw "Zip packaging failed" }
} else {
    Compress-Archive -Path (Join-Path $Stage "*") -DestinationPath $Zip
}
Remove-Item $Stage -Recurse -Force
$ZipHash = (Get-FileHash $Zip -Algorithm SHA256).Hash.ToLower()
Set-Content -Path "$Zip.sha256" -Value "$ZipHash  $(Split-Path $Zip -Leaf)" -Encoding ASCII
Write-Output "Package: $Zip"

$Iscc = @(
    (Get-Command iscc -ErrorAction SilentlyContinue | Select-Object -First 1).Source
    (Join-Path $env:LOCALAPPDATA "Programs\Inno Setup 6\ISCC.exe")
    (Join-Path $env:ProgramFiles "Inno Setup 6\ISCC.exe")
    (Join-Path ${env:ProgramFiles(x86)} "Inno Setup 6\ISCC.exe")
) | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
$Setup = $null
Log-Step "Building setup.exe (ISCC: $(if ($Iscc) { $Iscc } else { 'not found, skipping' }))"
if ($Iscc) {
    & $Iscc "/DAppVersion=$Version" (Join-Path $Root "installer\LightMusic.iss")
    if ($LASTEXITCODE -ne 0) { throw "Setup packaging failed" }
    $Setup = Join-Path (Join-Path $Root "dist") "LightMusic-v$Version-win64-setup.exe"
    if (-not (Test-Path $Setup)) { throw "Setup output missing" }
    if ((Split-Path $Setup -Parent) -ne (Resolve-Path $OutDir).Path) {
        Copy-Item $Setup $OutDir -Force
        $Setup = Join-Path $OutDir (Split-Path $Setup -Leaf)
    }
    $SetupHash = (Get-FileHash $Setup -Algorithm SHA256).Hash.ToLower()
    Set-Content -Path "$Setup.sha256" -Value "$SetupHash  $(Split-Path $Setup -Leaf)" -Encoding ASCII
    Write-Output "Setup: $Setup"
} else {
    Write-Warning "Inno Setup not found; skipping setup.exe (portable zip still built)"
}

if ($BackupDir -and $BackupDir -ne $OutDir) {
    New-Item -ItemType Directory -Force -Path $BackupDir | Out-Null
    $backup = @($Zip, "$Zip.sha256")
    if ($Setup) { $backup += @($Setup, "$Setup.sha256") }
    Copy-Item $backup $BackupDir -Force
    Write-Output "Backup updated: $BackupDir"
}

Write-Output "DONE LightMusic $Version"

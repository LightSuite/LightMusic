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

Get-Process LightMusic -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 300

& cmd /c "`"$(Join-Path $Root 'scripts\build.bat')`""
if ($LASTEXITCODE -ne 0) { throw "Build failed" }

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

if ($BackupDir -and $BackupDir -ne $OutDir) {
    New-Item -ItemType Directory -Force -Path $BackupDir | Out-Null
    Copy-Item $Zip, "$Zip.sha256" $BackupDir -Force
    Write-Output "Backup updated: $BackupDir"
}

Write-Output "DONE LightMusic $Version"

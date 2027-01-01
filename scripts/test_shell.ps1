# Shell-extension harness driver: builds fixtures under build\qa\shell-harness,
# compiles scripts\shell_harness.cpp against build\lmshellext.dll and runs it.
# The harness drives the COM cascade directly (no Explorer, no registry writes);
# LOCALAPPDATA is redirected to the harness workdir for the overflow list file.
# Exit 0 = pass.
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
Set-Location $root
$work = Join-Path $root "build\qa\shell-harness"
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $work, (Join-Path $work "dllhost"), (Join-Path $work "folder"), (Join-Path $work "appdata") | Out-Null

[IO.File]::WriteAllText((Join-Path $work "song one.mp3"), "x")
[IO.File]::WriteAllText((Join-Path $work "song2.flac"), "x")
[IO.File]::WriteAllText((Join-Path $work "note.txt"), "x")
for ($i = 0; $i -lt 70; $i++) {
    $name = ("longtrack_{0:d3}_" -f $i) + ("a" * 130) + ".mp3"
    [IO.File]::WriteAllText((Join-Path $work $name), "x")
}

if (-not (Test-Path (Join-Path $root "build\lmshellext.dll"))) {
    throw "build\lmshellext.dll missing (run scripts\build.bat first)"
}
$harness = Join-Path $work "lm-shell-harness.exe"
g++ -O2 -std=c++17 -o $harness (Join-Path $root "scripts\shell_harness.cpp") -lole32 -luuid -lshell32
if ($LASTEXITCODE -ne 0) { throw "harness compile failed" }
Copy-Item (Join-Path $root "build\lmshellext.dll") (Join-Path $work "dllhost\lmshellext.dll") -Force
Copy-Item $harness (Join-Path $work "dllhost\LightMusic.exe") -Force

$oldLocal = $env:LOCALAPPDATA
$env:LOCALAPPDATA = Join-Path $work "appdata"
try {
    & $harness (Join-Path $work "dllhost\lmshellext.dll") $work
    $code = $LASTEXITCODE
} finally {
    $env:LOCALAPPDATA = $oldLocal
}
exit $code

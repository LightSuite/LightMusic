# Incremental compile+link for LightMusic (invoked by scripts\build.bat).
# Recompiles only sources whose .cpp or tracked headers changed (via .d
# dependency files from -MMD), and relinks only when an object changed.
# COLUMNS/CXXFLAGS must stay in sync with build.bat.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $root

# Fail fast with a clear message instead of a linker permission error when
# the running app holds LightMusic.exe open.
$running = Get-Process -Name LightMusic -ErrorAction SilentlyContinue
if ($running) {
    Write-Host "error: LightMusic.exe is running (pid $($running[0].Id)). Close the app before building."
    exit 1
}

$cxxflags = @('-std=c++17','-O2','-Wall','-Wextra','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00','-DWINVER=0x0A00','-Isrc','-Isrc/core','-Isrc/platform','-Isrc/ui','-Ithird_party','-Ithird_party\ogg\include','-Ithird_party\opus\include','-Ithird_party\opusfile\include')
$ldlibs = @('-lmfplat','-lmfreadwrite','-lmf','-lmfuuid','-lpropsys','-lgdiplus','-ldwrite','-lgdi32','-luser32','-lshell32','-lshlwapi','-lcomdlg32','-lcomctl32','-lole32','-loleaut32','-luuid','-ladvapi32','-ldwmapi','-lavrt','-lwindowscodecs')
$thirdPartyLibs = @('build\third_party\libopusfile.a','build\third_party\libopus.a','build\third_party\libogg.a')

$objDir = 'build\obj'
New-Item -ItemType Directory -Force -Path $objDir | Out-Null

function Get-ObjPath([string]$src) {
    $name = ($src -replace '[\\/:\.]', '_')
    return Join-Path $objDir ($name + '.o')
}

function Test-NeedsRebuild([string]$src, [string]$obj) {
    if (-not (Test-Path $obj)) { return $true }
    $objTime = (Get-Item $obj).LastWriteTime
    if ((Get-Item $src).LastWriteTime -gt $objTime) { return $true }
    $dep = $obj -replace '\.o$', '.d'
    if (-not (Test-Path $dep)) { return $true }
    $text = (Get-Content $dep -Raw) -replace '\\\r?\n', ' '
    $colon = $text.IndexOf(':')
    if ($colon -lt 0) { return $true }
    $rest = $text.Substring($colon + 1)
    foreach ($token in ($rest -split '\s+' | Where-Object { $_ })) {
        $depPath = $token.Trim('"')
        if ((Test-Path $depPath) -and ((Get-Item $depPath).LastWriteTime -gt $objTime)) {
            return $true
        }
    }
    return $false
}

function Compile-One([string]$src) {
    $obj = Get-ObjPath $src
    $dep = $obj -replace '\.o$', '.d'
    & g++ @cxxflags -MMD -MP -MF $dep -c $src -o $obj
    if ($LASTEXITCODE -ne 0) { throw "compile failed: $src" }
    return $obj
}

function Build-ObjectSet([string[]]$sources, [string]$label) {
    $objects = @()
    $rebuilt = 0
    foreach ($src in $sources) {
        $obj = Get-ObjPath $src
        if (Test-NeedsRebuild $src $obj) {
            Write-Host "  CXX $src"
            $objects += Compile-One $src
            $rebuilt++
        } else {
            $objects += $obj
        }
    }
    Write-Host "$label`: $rebuilt recompiled, $($sources.Count) total"
    return $objects
}

function Test-NeedsLink([string]$exe, [string[]]$objects, [string[]]$extraInputs) {
    if (-not (Test-Path $exe)) { return $true }
    $exeTime = (Get-Item $exe).LastWriteTime
    foreach ($o in ($objects + $extraInputs)) {
        if ((Test-Path $o) -and ((Get-Item $o).LastWriteTime -gt $exeTime)) { return $true }
    }
    return $false
}

$guiSources = @(
    Get-ChildItem 'src\*.cpp' -File
    Get-ChildItem 'src\core\*.cpp' -File
    Get-ChildItem 'src\platform\*.cpp' -File
    Get-ChildItem 'src\ui\*.cpp' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object -Unique

$testSources = @(
    Get-ChildItem 'src\tests\*.cpp' -File
    Get-ChildItem 'src\core\*.cpp' -File
    Get-ChildItem 'src\platform\*.cpp' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object -Unique

# stb_vorbis object (only when its sources changed).
$stbObj = 'build\stb_vorbis.o'
$stbSrcs = @('third_party\stb_vorbis_wrap.c', 'third_party\stb_vorbis.c', 'third_party\stb_vorbis.h')
$stbStale = -not (Test-Path $stbObj)
if (-not $stbStale) {
    $objTime = (Get-Item $stbObj).LastWriteTime
    foreach ($s in $stbSrcs) {
        if ((Test-Path $s) -and ((Get-Item $s).LastWriteTime -gt $objTime)) { $stbStale = $true }
    }
}
if ($stbStale) {
    Write-Host '  CC third_party\stb_vorbis_wrap.c'
    & gcc -O2 -w -c -Ithird_party 'third_party\stb_vorbis_wrap.c' -o $stbObj
    if ($LASTEXITCODE -ne 0) { throw 'stb_vorbis compile failed' }
}

$guiObjects = @()
$testObjects = @()
try {
    Write-Host 'incremental build:'
    $guiObjects = Build-ObjectSet $guiSources 'app'
    $testObjects = Build-ObjectSet $testSources 'tests'
} catch {
    Write-Host "error: $($_.Exception.Message)"
    exit 1
}

$exe = 'build\LightMusic.exe'
if (Test-NeedsLink $exe $guiObjects @($stbObj, 'build\LightMusic.res') + $thirdPartyLibs) {
    Write-Host '  LINK build\LightMusic.exe'
    & g++ @cxxflags -municode -mwindows "-specs=$root\scripts\no-default-manifest.specs" `
        -static-libgcc -static-libstdc++ -o $exe $guiObjects $stbObj 'build\LightMusic.res' @thirdPartyLibs $ldlibs
    if ($LASTEXITCODE -ne 0) { exit 1 }
} else {
    Write-Host 'app up to date'
}

$testExe = 'build\LightMusic-tests.exe'
if (Test-NeedsLink $testExe $testObjects @($stbObj) + $thirdPartyLibs) {
    Write-Host '  LINK build\LightMusic-tests.exe'
    & g++ @cxxflags -static-libgcc -static-libstdc++ -o $testExe $testObjects $stbObj @thirdPartyLibs $ldlibs
    if ($LASTEXITCODE -ne 0) { exit 1 }
} else {
    Write-Host 'tests up to date'
}

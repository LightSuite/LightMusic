# Incremental compile+link for LightMusic (invoked by scripts\build.bat).
# Recompiles only sources whose .cpp or tracked headers changed (via .d
# dependency files from -MMD), and relinks only when an object changed.
# COLUMNS/CXXFLAGS must stay in sync with build.bat.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $root

# Fail fast with a clear message instead of a linker permission error when
# the build output itself is running. The installed app (different path)
# does not lock build\LightMusic.exe and must not block parallel DEV work.
$buildExePath = Join-Path $root 'build\LightMusic.exe'
$running = Get-Process -Name LightMusic -ErrorAction SilentlyContinue |
    Where-Object { $_.Path -eq $buildExePath }
if ($running) {
    Write-Host "error: build\LightMusic.exe is running (pid $($running[0].Id)). Close it before building."
    exit 1
}

$cxxflags = @('-std=c++17','-O2','-Wall','-Wextra','-Wno-attributes','-DUNICODE','-D_UNICODE','-D_WIN32_WINNT=0x0A00','-DWINVER=0x0A00','-Isrc','-Isrc/core','-Isrc/platform','-Isrc/ui','-Ithird_party','-Ithird_party\ogg\include','-Ithird_party\opus\include','-Ithird_party\opusfile\include')
$ldlibs = @('-lmf','-lmfuuid','-lpropsys','-lgdiplus','-ldwrite','-lgdi32','-luser32','-lshell32','-lshlwapi','-lcomdlg32','-lcomctl32','-lole32','-loleaut32','-luuid','-ladvapi32','-ldwmapi','-lavrt','-lwindowscodecs','-lwinhttp','-liphlpapi','-lws2_32','-lbcrypt')
# Optional compiler wrapper (CI sets LIGHTMUSIC_CXX="ccache g++").
$cxxParts = @(if ($env:LIGHTMUSIC_CXX) { @($env:LIGHTMUSIC_CXX -split '\s+' | Where-Object { $_ }) } else { @('g++') })
if ($cxxParts.Count -eq 0) { $cxxParts = @('g++') }
$cxxPrefix = if ($cxxParts.Count -gt 1) { @($cxxParts[1..($cxxParts.Count - 1)]) } else { @() }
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

function Quote-Arg([string]$value) {
    if ($value -match '[\s"]') {
        return '"' + ($value -replace '"', '\"') + '"'
    }
    return $value
}

function Build-ObjectSet([string[]]$sources, [string]$label) {
    $objects = @()
    $cores = [Environment]::ProcessorCount
    $jobCount = [Math]::Min(16, [Math]::Max(1, $cores))
    $running = @()
    $failed = $null
    $rebuilt = 0
    foreach ($src in $sources) {
        $obj = Get-ObjPath $src
        $objects += $obj
        if (-not (Test-NeedsRebuild $src $obj)) {
            continue
        }
        while ($running.Count -ge $jobCount) {
            $running = @($running | Where-Object { -not $_.Process.HasExited })
            if ($running.Count -ge $jobCount) {
                Start-Sleep -Milliseconds 20
            }
        }
        Write-Host "  CXX $src"
        $dep = $obj -replace '\.o$', '.d'
        $argList = @($cxxflags) + @('-MMD', '-MP', '-MF', $dep, '-c', $src, '-o', $obj)
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $cxxParts[0]
        $psi.Arguments = ((@($cxxPrefix) + $argList | ForEach-Object { Quote-Arg $_ }) -join ' ')
        $psi.UseShellExecute = $false
        $psi.CreateNoWindow = $false
        $proc = [System.Diagnostics.Process]::Start($psi)
        $running += [PSCustomObject]@{ Process = $proc; Source = $src }
        $rebuilt++
    }
    foreach ($job in $running) {
        $job.Process.WaitForExit()
        if ($job.Process.ExitCode -ne 0 -and -not $failed) {
            $failed = $job.Source
        }
    }
    if ($failed) {
        throw "compile failed: $failed"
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

$sharedSources = @(
    Get-ChildItem 'src\core\*.cpp' -File
    Get-ChildItem 'src\platform\*.cpp' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object -Unique

$guiOnlySources = @(
    Get-ChildItem 'src\*.cpp' -File
    Get-ChildItem 'src\ui\*.cpp' -File
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object -Unique

$testOnlySources = @(
    Get-ChildItem 'src\tests\*.cpp' -File
    # UI objects the tray-panel/dialogs render modes (tests only) paint
    # with; the same .o files the app links, so nothing is compiled twice.
    # options_dialog.cpp is deliberately absent: render_dialogs.cpp
    # unity-includes it, so linking its .o too would duplicate symbols.
    Get-Item 'src\ui\gfx.cpp', 'src\ui\text.cpp', 'src\ui\theme.cpp', 'src\ui\cover_art.cpp',
             'src\ui\dialog_chrome.cpp', 'src\ui\themed_edit.cpp', 'src\ui\app_icon.cpp'
) | ForEach-Object { $_.FullName.Replace($root + '\', '') } | Sort-Object -Unique
# The main-window render mode (tests only) paints the real MainWindow/App
# code, so the tests exe also links the GUI/App objects (the same .o files
# the app links, compiled once). Excluded: src\main.cpp (the tests exe has
# its own entry point), src\ui\tray_panel.cpp (unity-included by
# render_tray_panel.cpp) and src\ui\options_dialog.cpp (unity-included by
# render_dialogs.cpp); linking those .o files would duplicate symbols.
$guiForTests = @(
    $guiOnlySources | Where-Object { $_ -notin @('src\main.cpp', 'src\ui\tray_panel.cpp', 'src\ui\options_dialog.cpp') }
)
$testOnlySources = @($testOnlySources + $guiForTests | Sort-Object -Unique)

# Resource object (only when the .rc or any referenced resource input changed).
$resObj = 'build\LightMusic.res'
$resInputs = @('resources\LightMusic.rc', 'resources\lightmusic.ico',
               'src\app_version.h', 'src\app.manifest')
$resStale = -not (Test-Path $resObj)
if (-not $resStale) {
    $resTime = (Get-Item $resObj).LastWriteTime
    foreach ($inputPath in $resInputs) {
        if ((Test-Path $inputPath) -and ((Get-Item $inputPath).LastWriteTime -gt $resTime)) {
            $resStale = $true
            break
        }
    }
}
if ($resStale) {
    Write-Host '  RC resources\LightMusic.rc'
    & windres -I src resources\LightMusic.rc -O coff -o $resObj
    if ($LASTEXITCODE -ne 0) {
        throw 'resource compile failed'
    }
}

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

$sharedObjects = @()
$guiObjects = @()
$testObjects = @()
try {
    Write-Host 'incremental build:'
    # core/platform objects are shared by the app and the test binary: compile
    # them once instead of rebuilding the same translation units twice.
    $sharedObjects = Build-ObjectSet $sharedSources 'shared'
    $guiOnlyObjects = Build-ObjectSet $guiOnlySources 'app'
    $testOnlyObjects = Build-ObjectSet $testOnlySources 'tests'
    $guiObjects = $sharedObjects + $guiOnlyObjects
    $testObjects = $sharedObjects + $testOnlyObjects
} catch {
    Write-Host "error: $($_.Exception.Message)"
    exit 1
}

$exe = 'build\LightMusic.exe'
if (Test-NeedsLink $exe $guiObjects (@($stbObj, 'build\LightMusic.res') + $thirdPartyLibs)) {
    Write-Host '  LINK build\LightMusic.exe'
    & g++ @cxxflags -municode -mwindows "-specs=$root\scripts\no-default-manifest.specs" `
        -static -static-libgcc -static-libstdc++ -o $exe $guiObjects $stbObj 'build\LightMusic.res' @thirdPartyLibs @ldlibs
    if ($LASTEXITCODE -ne 0) { exit 1 }
} else {
    Write-Host 'app up to date'
}

# DEV copy: same binary, detected at startup by exe name / --dev and run with
# isolated data + identity next to the installed app.
try {
    Copy-Item $exe 'build\LightMusic-DEV.exe' -Force
} catch {
    Write-Host "warning: could not refresh build\LightMusic-DEV.exe (running?): $($_.Exception.Message)"
}

$testExe = 'build\LightMusic-tests.exe'
if (Test-NeedsLink $testExe $testObjects (@($stbObj) + $thirdPartyLibs)) {
    Write-Host '  LINK build\LightMusic-tests.exe'
    & g++ @cxxflags -static -static-libgcc -static-libstdc++ -o $testExe $testObjects $stbObj @thirdPartyLibs $ldlibs
    if ($LASTEXITCODE -ne 0) { exit 1 }
} else {
    Write-Host 'tests up to date'
}

# ---- Explorer shell extension DLL + sparse identity package ----
$shellDll = 'build\lmshellext.dll'
$shellRes = 'build\lmshellext.res'
function Test-AnyNewer([string]$target, [string[]]$inputs) {
    if (-not (Test-Path $target)) { return $true }
    $t = (Get-Item $target).LastWriteTime
    foreach ($p in $inputs) {
        if ((Test-Path $p) -and ((Get-Item $p).LastWriteTime -gt $t)) { return $true }
    }
    return $false
}
if (Test-AnyNewer $shellRes @('src\shell\lmshellext.rc', 'src\shell\lmshellext.manifest', 'src\app_version.h')) {
    Write-Host '  RC src\shell\lmshellext.rc'
    & windres -I src -I src\shell src\shell\lmshellext.rc -O coff -o $shellRes
    if ($LASTEXITCODE -ne 0) { throw 'lmshellext resource compile failed' }
}
if (Test-AnyNewer $shellDll @('src\shell\lmshellext.cpp', 'src\assoc_support.h', $shellRes)) {
    Write-Host '  LINK build\lmshellext.dll'
    & g++ @cxxflags -Isrc\shell -shared -static -o $shellDll src\shell\lmshellext.cpp $shellRes `
        -lole32 -luuid -lshell32 -ladvapi32
    if ($LASTEXITCODE -ne 0) { throw 'lmshellext dll link failed' }
}
$identityMsix = 'build\LightMusic.identity.msix'
$identityCer = 'build\lm-sign.cer'
$identityInputs = @(Get-ChildItem 'resources\shellext' -Recurse -File | ForEach-Object { $_.FullName }) +
    @('src\app_version.h', 'scripts\make-identity.ps1')
if ((Test-AnyNewer $identityMsix $identityInputs) -or -not (Test-Path $identityCer)) {
    Write-Host '  IDENTITY build\LightMusic.identity.msix'
    & pwsh -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'scripts\make-identity.ps1')
    if ($LASTEXITCODE -ne 0) { throw 'make-identity failed' }
}

# ---- Setup / uninstaller (embeds build\LightMusic.exe as RCDATA 501) ----
$setupSrc = 'src\setup\setup.cpp'
$setupObj = Get-ObjPath $setupSrc
$setupCompiled = $false
if (Test-NeedsRebuild $setupSrc $setupObj) {
    Write-Host "  CXX $setupSrc"
    $dep = $setupObj -replace '\.o$', '.d'
    $argList = @($cxxflags) + @('-MMD', '-MP', '-MF', $dep, '-c', $setupSrc, '-o', $setupObj)
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $cxxParts[0]
    $psi.Arguments = ((@($cxxPrefix) + $argList | ForEach-Object { Quote-Arg $_ }) -join ' ')
    $psi.UseShellExecute = $false
    $proc = [System.Diagnostics.Process]::Start($psi)
    $proc.WaitForExit()
    if ($proc.ExitCode -ne 0) {
        Write-Host "error: compile failed: $setupSrc"
        exit 1
    }
    $setupCompiled = $true
}
$setupRes = 'build\LightMusicSetup.res'
$setupResInputs = @('resources\LightMusicSetup.rc', 'resources\lightmusic.ico',
                    'src\setup\setup.manifest', 'src\app_version.h', 'build\LightMusic.exe',
                    'build\lmshellext.dll', 'build\LightMusic.identity.msix', 'build\lm-sign.cer',
                    'resources\shellext\AppxManifest.xml') +
    @(Get-ChildItem 'resources\shellext\Assets' -File | ForEach-Object { $_.FullName })
$setupResStale = -not (Test-Path $setupRes)
if (-not $setupResStale) {
    $setupResTime = (Get-Item $setupRes).LastWriteTime
    foreach ($inputPath in $setupResInputs) {
        if ((Test-Path $inputPath) -and ((Get-Item $inputPath).LastWriteTime -gt $setupResTime)) {
            $setupResStale = $true
            break
        }
    }
}
if ($setupResStale) {
    Write-Host '  RC resources\LightMusicSetup.rc'
    & windres -I src -I resources resources\LightMusicSetup.rc -O coff -o $setupRes
    if ($LASTEXITCODE -ne 0) { throw 'setup resource compile failed' }
}
$setupUiObjs = @('src\ui\theme.cpp', 'src\ui\text.cpp', 'src\ui\gfx.cpp',
                 'src\ui\app_icon.cpp') | ForEach-Object { Get-ObjPath $_ }
$setupAssocObj = Get-ObjPath 'src\platform\assoc_registry.cpp'
$setupExe = 'build\LightMusicSetup.exe'
$setupLibs = @('-lgdiplus', '-ldwrite', '-lgdi32', '-luser32', '-lshell32', '-lshlwapi',
               '-lcomdlg32', '-lcomctl32', '-lole32', '-loleaut32', '-luuid', '-ladvapi32',
               '-ldwmapi')
if ($setupCompiled -or (Test-NeedsLink $setupExe (@($setupObj, $setupAssocObj) + $setupUiObjs) @($setupRes))) {
    Write-Host '  LINK build\LightMusicSetup.exe'
    & g++ @cxxflags -municode -mwindows "-specs=$root\scripts\no-default-manifest.specs" `
        -static -static-libgcc -static-libstdc++ -o $setupExe $setupObj $setupAssocObj @setupUiObjs $setupRes @setupLibs
    if ($LASTEXITCODE -ne 0) { exit 1 }
} else {
    Write-Host 'setup up to date'
}

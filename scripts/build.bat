@echo off
setlocal enabledelayedexpansion
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if not exist "%ROOT%\build" mkdir "%ROOT%\build"

pushd "%ROOT%\resources"
windres -I "%ROOT%\src" LightMusic.rc -O coff -o "%ROOT%\build\LightMusic.res"
if errorlevel 1 (popd & exit /b 1)
popd

REM Compile flags and source lists live in scripts\build-incremental.ps1.

pushd "%ROOT%"

if not exist "%ROOT%\build\third_party" mkdir "%ROOT%\build\third_party"
if exist "%ROOT%\build\third_party\libogg.a" goto :ogg_built
call :build_ogg
if errorlevel 1 (popd & exit /b 1)
:ogg_built
if exist "%ROOT%\build\third_party\libopus.a" goto :opus_built
call :build_opus
if errorlevel 1 (popd & exit /b 1)
:opus_built
if exist "%ROOT%\build\third_party\libopusfile.a" goto :opusfile_built
call :build_opusfile
if errorlevel 1 (popd & exit /b 1)
:opusfile_built

REM Incremental compile+link: only changed objects are rebuilt (see .ps1).
powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%\scripts\build-incremental.ps1"
if errorlevel 1 (popd & exit /b 1)

"build\LightMusic-tests.exe"
if errorlevel 1 (popd & exit /b 1)
popd

echo BUILD_OK
exit /b 0

:build_ogg
echo Building libogg...
if not exist "%ROOT%\build\third_party\ogg" mkdir "%ROOT%\build\third_party\ogg"
if exist "%ROOT%\build\third_party\libogg.a" del /q "%ROOT%\build\third_party\libogg.a"
gcc -O2 -w -c -I"%ROOT%\third_party\ogg\include" "%ROOT%\third_party\ogg\src\bitwise.c" -o "%ROOT%\build\third_party\ogg\bitwise.o"
if errorlevel 1 exit /b 1
gcc -O2 -w -c -I"%ROOT%\third_party\ogg\include" "%ROOT%\third_party\ogg\src\framing.c" -o "%ROOT%\build\third_party\ogg\framing.o"
if errorlevel 1 exit /b 1
ar rcs "%ROOT%\build\third_party\libogg.a" "%ROOT%\build\third_party\ogg\bitwise.o" "%ROOT%\build\third_party\ogg\framing.o"
if errorlevel 1 exit /b 1
exit /b 0

:build_opus
echo Building libopus...
if not exist "%ROOT%\build\third_party\opus" mkdir "%ROOT%\build\third_party\opus"
if exist "%ROOT%\build\third_party\libopus.a" del /q "%ROOT%\build\third_party\libopus.a"
for /r "%ROOT%\third_party\opus" %%f in (*.c) do (
  gcc -O2 -w -std=c99 -DOPUS_BUILD -DVAR_ARRAYS -DENABLE_HARDENING -DDISABLE_DEBUG_FLOAT -I"%ROOT%\third_party\opus\include" -I"%ROOT%\third_party\opus\src" -I"%ROOT%\third_party\opus\celt" -I"%ROOT%\third_party\opus\silk" -I"%ROOT%\third_party\opus\silk\float" -c "%%f" -o "%ROOT%\build\third_party\opus\%%~nf.o"
  if errorlevel 1 exit /b 1
)
for %%o in ("%ROOT%\build\third_party\opus\*.o") do (
  ar rcs "%ROOT%\build\third_party\libopus.a" "%%~fo"
  if errorlevel 1 exit /b 1
)
exit /b 0

:build_opusfile
echo Building libopusfile...
if not exist "%ROOT%\build\third_party\opusfile" mkdir "%ROOT%\build\third_party\opusfile"
if exist "%ROOT%\build\third_party\libopusfile.a" del /q "%ROOT%\build\third_party\libopusfile.a"
for %%f in (opusfile info internal stream) do (
  gcc -O2 -w -I"%ROOT%\third_party\ogg\include" -I"%ROOT%\third_party\opus\include" -I"%ROOT%\third_party\opusfile\include" -c "%ROOT%\third_party\opusfile\src\%%f.c" -o "%ROOT%\build\third_party\opusfile\%%f.o"
  if errorlevel 1 exit /b 1
)
ar rcs "%ROOT%\build\third_party\libopusfile.a" "%ROOT%\build\third_party\opusfile\opusfile.o" "%ROOT%\build\third_party\opusfile\info.o" "%ROOT%\build\third_party\opusfile\internal.o" "%ROOT%\build\third_party\opusfile\stream.o"
if errorlevel 1 exit /b 1
exit /b 0

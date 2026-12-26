@echo off
setlocal enabledelayedexpansion
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if not exist "%ROOT%\build" mkdir "%ROOT%\build"

pushd "%ROOT%"

REM Compile flags and source lists live in scripts\build-incremental.ps1.
powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%\scripts\build-thirdparty.ps1"
if errorlevel 1 (popd & exit /b 1)

REM Incremental compile+link: only changed objects are rebuilt (see .ps1).
powershell -NoProfile -ExecutionPolicy Bypass -File "%ROOT%\scripts\build-incremental.ps1"
if errorlevel 1 (popd & exit /b 1)

if "%~1"=="skip-tests" (popd & goto :done)

"build\LightMusic-tests.exe"
if errorlevel 1 (popd & exit /b 1)
popd

:done
echo BUILD_OK
exit /b 0

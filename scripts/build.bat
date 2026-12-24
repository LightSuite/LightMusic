@echo off
setlocal enabledelayedexpansion
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if not exist "%ROOT%\build" mkdir "%ROOT%\build"

pushd "%ROOT%\resources"
windres -I "%ROOT%\src" LightMusic.rc -O coff -o "%ROOT%\build\LightMusic.res"
if errorlevel 1 (popd & exit /b 1)
popd

set "CXXFLAGS=-std=c++17 -O2 -Wall -Wextra -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -Isrc -Isrc/core -Isrc/platform -Isrc/ui -Ithird_party -Ithird_party\ogg\include -Ithird_party\opus\include -Ithird_party\opusfile\include"
set "LDLIBS=-lmfplat -lmfreadwrite -lmf -lmfuuid -lpropsys -lgdiplus -ldwrite -lgdi32 -luser32 -lshell32 -lshlwapi -lcomdlg32 -lcomctl32 -lole32 -loleaut32 -luuid -ladvapi32 -ldwmapi -lavrt -lwindowscodecs"

set "GUI_SRC="
for %%f in ("%ROOT%\src\*.cpp") do set "GUI_SRC=!GUI_SRC! "%%~ff""
for %%f in ("%ROOT%\src\core\*.cpp") do set "GUI_SRC=!GUI_SRC! "%%~ff""
for %%f in ("%ROOT%\src\platform\*.cpp") do set "GUI_SRC=!GUI_SRC! "%%~ff""
for %%f in ("%ROOT%\src\ui\*.cpp") do set "GUI_SRC=!GUI_SRC! "%%~ff""

set "TEST_SRC="
for %%f in ("%ROOT%\src\tests\*.cpp") do set "TEST_SRC=!TEST_SRC! "%%~ff""
for %%f in ("%ROOT%\src\core\*.cpp") do set "TEST_SRC=!TEST_SRC! "%%~ff""
for %%f in ("%ROOT%\src\platform\*.cpp") do set "TEST_SRC=!TEST_SRC! "%%~ff""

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

gcc -O2 -w -c -Ithird_party "third_party\stb_vorbis_wrap.c" -o "build\stb_vorbis.o"
if errorlevel 1 (popd & exit /b 1)

g++ %CXXFLAGS% -municode -mwindows -specs="%ROOT%\scripts\no-default-manifest.specs" -static-libgcc -static-libstdc++ -o "build\LightMusic.exe" ^
  !GUI_SRC! ^
  "build\stb_vorbis.o" ^
  "build\LightMusic.res" ^
  "%ROOT%\build\third_party\libopusfile.a" ^
  "%ROOT%\build\third_party\libopus.a" ^
  "%ROOT%\build\third_party\libogg.a" ^
  %LDLIBS%
if errorlevel 1 (popd & exit /b 1)

g++ %CXXFLAGS% -static-libgcc -static-libstdc++ -o "build\LightMusic-tests.exe" ^
  !TEST_SRC! ^
  "build\stb_vorbis.o" ^
  "%ROOT%\build\third_party\libopusfile.a" ^
  "%ROOT%\build\third_party\libopus.a" ^
  "%ROOT%\build\third_party\libogg.a" ^
  %LDLIBS%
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

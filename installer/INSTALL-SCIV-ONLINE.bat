@echo off
setlocal EnableExtensions EnableDelayedExpansion
title SCIV Online - installer
:: =============================================================================
::  SCIV Online - installer
::
::  Builds Soulcalibur IV (Xbox 360) recompiled for PC, with online play, from
::  YOUR copy of the game. This repository has no game files: the installer
::  downloads the base project (FluffyQuack's recomp), applies our changes
::  (patches\sciv-online.patch), recompiles your default.xex and builds
::  everything on your PC.
::
::  Needs: Windows 10/11 64-bit, ~15 GB free (tools + build), internet, and the
::  game folder extracted from the disc with title update 2 applied.
::
::  Unattended mode (used by the launcher): SCIV_GAME, SCIV_SERVER,
::  SCIV_GAMERTAG, SCIV_NOPAUSE=1
:: =============================================================================

set "PAUSA=pause"
if defined SCIV_NOPAUSE set "PAUSA=rem"
set "REPO=%~dp0.."
for %%i in ("%REPO%") do set "REPO=%%~fi"
set "BASE_URL=https://github.com/FluffyQuack/rexglue-SoulCaliburIV.git"
set "XEX_SHA1_ORIGINAL=a53f830cd5fadaafd48988b8ff1529ebf7649796"

if not exist "%REPO%\patches\BASE_COMMIT.txt" (echo ERROR: patches\BASE_COMMIT.txt not found. Download the full repository. & %PAUSA% & exit /b 1)
if not exist "%REPO%\patches\sciv-online.patch" (echo ERROR: patches\sciv-online.patch not found. & %PAUSA% & exit /b 1)
set /p BASE_COMMIT=<"%REPO%\patches\BASE_COMMIT.txt"
set /p XEX_SHA1=<"%REPO%\installer\default.xex.sha1"
set "XEX_SHA1=%XEX_SHA1: =%"

echo.
echo  =========================================================
echo    SCIV Online - installer
echo  =========================================================
echo   1. Installs the build tools (first time only)
echo   2. Checks your copy of the game
echo   3. Recompiles and builds the game on your PC (30 min - 2 h)
echo   4. Installs the SCIV Online launcher
echo  =========================================================
echo.

:: ---------------------------------------------------------------- 1. tools
echo [1/4] Build tools...
call :tools
if errorlevel 1 (%PAUSA% & exit /b 1)

:: ---------------------------------------------------------------- 2. game folder
echo.
echo [2/4] Pick the game folder (the one with default.xex, or with your .iso)...
set "GAME=%SCIV_GAME%"
if not defined GAME for /f "usebackq delims=" %%p in (`powershell -NoProfile -STA -Command "Add-Type -AssemblyName System.Windows.Forms; $d = New-Object System.Windows.Forms.FolderBrowserDialog; $d.Description = 'Soulcalibur IV folder (with default.xex, or with your .iso file)'; if ($d.ShowDialog() -eq 'OK') { $d.SelectedPath }"`) do set "GAME=%%p"
if not defined GAME (
  set /p "GAME=Game folder path: "
)
if not exist "%GAME%\" (echo ERROR: folder not found: "%GAME%". & %PAUSA% & exit /b 1)

:: The build needs plain paths and lots of space: check before starting.
powershell -NoProfile -Command "if ($env:GAME -match '[^\x00-\x7F]') { exit 1 }"
if errorlevel 1 (
  echo ERROR: the game folder path has accents or special characters:
  echo     %GAME%
  echo   The build tools can fail with paths like that. Move the game folder to a
  echo   simple path, for example C:\Games\SCIV or D:\Games\SCIV, and run again.
  %PAUSA% & exit /b 1
)
echo "%GAME%" | findstr /i "OneDrive" >nul && (
  echo ERROR: the game folder is inside OneDrive:
  echo     %GAME%
  echo   OneDrive would try to upload the whole build ^(several GB^). Move the game
  echo   folder out of OneDrive/Desktop, for example to C:\Games\SCIV, and run again.
  %PAUSA% & exit /b 1
)
set "FREEGB="
for /f "usebackq delims=" %%g in (`powershell -NoProfile -Command "[math]::Floor((Get-PSDrive -Name ((Get-Item -LiteralPath $env:GAME).PSDrive.Name)).Free/1GB)"`) do set "FREEGB=%%g"
if defined FREEGB if !FREEGB! LSS 12 (
  echo ERROR: not enough free space on the game folder's drive: !FREEGB! GB free.
  echo   The build needs about 12 GB there. Free some space, or move the game
  echo   folder to another drive, and run again.
  %PAUSA% & exit /b 1
)
if defined FREEGB echo     Free space: !FREEGB! GB

:: Only the disc image (.iso)? Extract it here.
if not exist "%GAME%\default.xex" (
  set "ISO="
  for %%i in ("%GAME%\*.iso") do if not defined ISO set "ISO=%%~fi"
  if defined ISO (
    echo     Found the disc image: !ISO!
    powershell -NoProfile -ExecutionPolicy Bypass -File "%REPO%\installer\extract-iso.ps1" -Iso "!ISO!" -Dest "%GAME%" -ToolDir "%GAME%\_sciv_online\tools"
    if errorlevel 1 (echo ERROR: could not extract the ISO. & %PAUSA% & exit /b 1)
  )
)
if not exist "%GAME%\default.xex" (echo ERROR: default.xex not found in "%GAME%". & %PAUSA% & exit /b 1)

call :sha1 "%GAME%\default.xex" H
if /i "!H!"=="%XEX_SHA1_ORIGINAL%" (
  echo     default.xex is not patched. Applying title update 2...
  if not exist "%GAME%\default.xexp" (
    echo ERROR: title update 2 ^(default.xexp^) is missing. Copy it from your
    echo Xbox 360 into the game folder and run the installer again.
    %PAUSA% & exit /b 1
  )
  if not exist "%GAME%\xextool.exe" (
    echo ERROR: put xextool.exe in the game folder so the patch can be applied.
    %PAUSA% & exit /b 1
  )
  if not exist "%GAME%\default.xex.original" copy /y "%GAME%\default.xex" "%GAME%\default.xex.original" >nul
  pushd "%GAME%"
  xextool.exe -p default.xexp default.xex
  popd
  call :sha1 "%GAME%\default.xex" H
)
if /i not "!H!"=="%XEX_SHA1%" (
  echo ERROR: your default.xex is a different version.
  echo   yours:    !H!
  echo   expected: %XEX_SHA1%  ^(Xbox 360, title update 2^)
  %PAUSA% & exit /b 1
)
echo     Game copy verified.

set "SERVER=127.0.0.1:36000"
if exist "%REPO%\default-server.txt" set /p SERVER=<"%REPO%\default-server.txt"
set "GAMERTAG=%SCIV_GAMERTAG%"
if defined SCIV_SERVER (
  set "SERVER=%SCIV_SERVER%"
) else (
  echo.
  echo Matchmaking server address.
  set "SERVER_IN="
  set /p "SERVER_IN=Press Enter to use !SERVER!, or type another one: "
  if defined SERVER_IN set "SERVER=!SERVER_IN!"
  set /p "GAMERTAG=Your online name (Enter = your Windows user name): "
)

:: ---------------------------------------------------------------- 3. build
set "W=%GAME%\_sciv_online"
set "LOG=%W%\install.log"
if not exist "%W%" mkdir "%W%"
echo.
echo [3/4] Building. Progress is written to:
echo     %LOG%
echo     (30 minutes to 2 hours the first time)
call :build > "%LOG%" 2>&1
if errorlevel 1 (
  echo.
  echo BUILD FAILED. Check the end of:
  echo     %LOG%
  %PAUSA% & exit /b 1
)

:: ---------------------------------------------------------------- 4. install
echo.
echo [4/4] Installing into the game folder...
if exist "%GAME%\sciv.exe" if not exist "%GAME%\before-sciv-online\sciv.exe" (
  mkdir "%GAME%\before-sciv-online" 2>nul
  copy /y "%GAME%\sciv.exe" "%GAME%\before-sciv-online\" >nul
  if exist "%GAME%\rexruntime.dll" copy /y "%GAME%\rexruntime.dll" "%GAME%\before-sciv-online\" >nul
)
copy /y "%W%\src\sciv\out\build\win-amd64-release\sciv.exe" "%GAME%\" >nul || goto copy_failed
copy /y "%W%\sdk\bin\rexruntime.dll" "%GAME%\" >nul || goto copy_failed
copy /y "%W%\sdk\bin\TracyClient.dll" "%GAME%\" >nul || goto copy_failed
copy /y "%W%\sciv-server.exe" "%GAME%\" >nul || goto copy_failed
:: the launcher may be running (update started from the launcher): rename the old one
if exist "%GAME%\SCIV-Online.exe" (
  del /f /q "%GAME%\SCIV-Online.old.exe" >nul 2>&1
  move /y "%GAME%\SCIV-Online.exe" "%GAME%\SCIV-Online.old.exe" >nul
)
copy /y "%W%\SCIV-Online.exe" "%GAME%\" >nul || goto copy_failed
if exist "%REPO%\VERSION.txt" copy /y "%REPO%\VERSION.txt" "%W%\installed-version.txt" >nul
if exist "%REPO%\repo-url.txt" copy /y "%REPO%\repo-url.txt" "%W%\repo-url.txt" >nul
powershell -NoProfile -Command "$s=(New-Object -ComObject WScript.Shell).CreateShortcut([Environment]::GetFolderPath('Desktop')+'\SCIV Online.lnk'); $s.TargetPath='%GAME%\SCIV-Online.exe'; $s.WorkingDirectory='%GAME%'; $s.Save()" >nul 2>&1

:: Online settings (keeps the rest of sciv.toml)
if exist "%GAME%\sciv.toml" (
  findstr /v /i /b /c:"online_server" /c:"online_gamertag" /c:"online_instance" "%GAME%\sciv.toml" > "%W%\sciv.toml.tmp"
) else (
  type nul > "%W%\sciv.toml.tmp"
)
>> "%W%\sciv.toml.tmp" echo # SCIV Online
>> "%W%\sciv.toml.tmp" echo online_server = "%SERVER%"
>> "%W%\sciv.toml.tmp" echo online_gamertag = "%GAMERTAG%"
move /y "%W%\sciv.toml.tmp" "%GAME%\sciv.toml" >nul

:: Allow the game and the server through Windows Firewall (one permission prompt)
powershell -NoProfile -ExecutionPolicy Bypass -File "%REPO%\installer\firewall.ps1" -Game "%GAME%"

(
  echo @echo off
  echo cd /d "%%~dp0"
  echo start "" sciv.exe
) > "%GAME%\PLAY-ONLINE.bat"
(
  echo @echo off
  echo :: SCIV Online matchmaking server. Keep it open while playing.
  echo :: Open sessions: http://127.0.0.1:36000/
  echo cd /d "%%~dp0"
  echo title SCIV Online - server
  echo sciv-server.exe 36000
  echo pause
) > "%GAME%\START-SERVER.bat"

echo.
echo  =========================================================
echo   DONE!
echo   - Launcher:  "SCIV Online" shortcut on your Desktop
echo   - Play:      %GAME%\PLAY-ONLINE.bat
echo   - Server:    %GAME%\START-SERVER.bat
echo     ^(only the person hosting the server needs it^)
echo   - Matchmaking server: %SERVER%
echo  =========================================================
if not defined SCIV_NOPAUSE start "" "%GAME%\SCIV-Online.exe"
%PAUSA%
exit /b 0

:copy_failed
echo ERROR copying files. Close the game if it is open and run this again.
%PAUSA%
exit /b 1

:: =============================================================================
:sha1
:: %1 = file, %2 = output variable
set "%~2="
for /f "skip=1 delims=" %%h in ('certutil -hashfile "%~1" SHA1') do (
  if not defined %~2 set "%~2=%%h"
)
set "%~2=!%~2: =!"
exit /b 0

:: =============================================================================
:tools
set "PATH=%ProgramFiles%\LLVM\bin;%ProgramFiles%\CMake\bin;%ProgramFiles%\Git\cmd;%LOCALAPPDATA%\Microsoft\WinGet\Links;%PATH%"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "FALTA="
where git >nul 2>&1 || set "FALTA=!FALTA! Git.Git"
where cmake >nul 2>&1 || set "FALTA=!FALTA! Kitware.CMake"
where ninja >nul 2>&1 || set "FALTA=!FALTA! Ninja-build.Ninja"
where clang++ >nul 2>&1 || set "FALTA=!FALTA! LLVM.LLVM"
reg query "HKLM\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64" /v Installed >nul 2>&1 || set "FALTA=!FALTA! Microsoft.VCRedist.2015+.x64"
set "TEMVS="
if exist "%VSWHERE%" (
  for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "TEMVS=1"
)
if not defined FALTA if defined TEMVS (echo     Build tools already installed. & exit /b 0)
winget --version >nul 2>&1 || (echo ERROR: winget not found. Update "App Installer" from the Microsoft Store. & exit /b 1)
if defined FALTA echo     Installing:%FALTA%
if not defined TEMVS echo     + Visual Studio 2022 Build Tools ^(~8 GB, takes the longest^)
echo     Windows will ask for administrator permission for each installer.
for %%p in (%FALTA%) do (
  winget install -e --id %%p --accept-package-agreements --accept-source-agreements
)
if not defined TEMVS (
  winget install -e --id Microsoft.VisualStudio.2022.BuildTools --accept-package-agreements --accept-source-agreements --override "--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --add Microsoft.VisualStudio.Component.VC.Tools.x86.x64 --add Microsoft.VisualStudio.Component.Windows11SDK.22621 --includeRecommended"
)
where git >nul 2>&1 || (echo ERROR: Git did not install. Restart your PC and run the installer again. & exit /b 1)
where cmake >nul 2>&1 || (echo ERROR: CMake did not install. Restart your PC and run the installer again. & exit /b 1)
where ninja >nul 2>&1 || (echo ERROR: Ninja did not install. Restart your PC and run the installer again. & exit /b 1)
where clang++ >nul 2>&1 || (echo ERROR: LLVM did not install. Restart your PC and run the installer again. & exit /b 1)
exit /b 0

:: =============================================================================
:build
echo === %date% %time% start
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo ERROR: Visual Studio Build Tools not found & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1

echo === base project %BASE_COMMIT%
if not exist "%W%\src\.git" (
  git clone "%BASE_URL%" "%W%\src" || exit /b 1
)
pushd "%W%\src"
git fetch origin || exit /b 1
git checkout -f %BASE_COMMIT% || exit /b 1
:: remove new files left by a previous install (the patch creates some)
git clean -fdq -- src include sciv/src
git submodule update --init --recursive || exit /b 1
powershell -NoProfile -ExecutionPolicy Bypass -File "%REPO%\installer\fix-symlinks.ps1" -Repo "%W%\src" || exit /b 1

echo === SCIV Online patch
git apply --whitespace=nowarn "%REPO%\patches\sciv-online.patch" || exit /b 1

echo === your copy of the game
if not exist "Assets\SCIV" mkdir "Assets\SCIV"
copy /y "%GAME%\default.xex" "Assets\SCIV\default.xex" || exit /b 1

echo === ReXGlue runtime
cmake --preset win-amd64 -DCMAKE_INSTALL_PREFIX="%W%\sdk" || exit /b 1
cmake --build out/build/win-amd64 --target install || exit /b 1

echo === recompiling default.xex
pushd sciv
"%W%\sdk\bin\rexglue.exe" -f codegen sciv_manifest.toml < nul || exit /b 1
echo === building the game
cmake --preset win-amd64-release -DCMAKE_PREFIX_PATH="%W%\sdk" || exit /b 1
cmake --build --preset win-amd64-release || exit /b 1
popd
popd

echo === matchmaking server
clang++ -std=c++17 -O2 -I "%W%\src\thirdparty\inja\third_party\include\nlohmann" "%REPO%\server\sciv_server.cpp" -o "%W%\sciv-server.exe" -lws2_32 || exit /b 1
echo === launcher
set "IMG=%W%\src\thirdparty\imgui"
set "RESARG="
llvm-rc /FO "%W%\launcher.res" "%REPO%\launcher\launcher.rc" && set RESARG="%W%\launcher.res"
clang++ -std=c++17 -O2 -DUNICODE -D_UNICODE -I "%IMG%" -I "%IMG%\backends" -I "%REPO%\launcher" -I "%W%\src\thirdparty\inja\third_party\include\nlohmann" "%REPO%\launcher\launcher.cpp" "%REPO%\launcher\platform_win32.cpp" "%IMG%\imgui.cpp" "%IMG%\imgui_draw.cpp" "%IMG%\imgui_tables.cpp" "%IMG%\imgui_widgets.cpp" "%IMG%\backends\imgui_impl_win32.cpp" "%IMG%\backends\imgui_impl_dx11.cpp" %RESARG% -o "%W%\SCIV-Online.exe" -ld3d11 -ldxgi -ld3dcompiler -ldwmapi -lwinhttp -luser32 -lgdi32 -lshell32 -lole32 -Wl,/SUBSYSTEM:WINDOWS || exit /b 1
echo === %date% %time% end
exit /b 0

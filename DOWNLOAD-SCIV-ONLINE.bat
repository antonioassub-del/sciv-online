@echo off
setlocal EnableExtensions
title Soulcalibur IV Online - installer
mode con: cols=100 lines=45 >nul 2>&1
color 0E
set "REPO=antonioassub-del/sciv-online"
set "DEST=%USERPROFILE%\SCIV-Online-installer"

cls
echo.
echo   ================================================================================
echo                        S O U L C A L I B U R   I V   O N L I N E
echo              Soulcalibur IV (Xbox 360) recompiled for PC, with online play
echo   ================================================================================
echo.
echo   This installer builds the game ON YOUR PC, from YOUR original copy:
echo.
echo     - recompiles your default.xex with our recompiler (ReXGlue)
echo     - applies the custom character fix (pink colour bug)
echo     - adds online play (matchmaking server, Xbox LIVE is back)
echo     - installs the "SCIV Online" launcher (play, online, updates)
echo.
echo   No game files are included in this installer.
echo.
echo   --------------------------------------------------------------------------------
echo    BEFORE YOU CONTINUE, YOU NEED:
echo   --------------------------------------------------------------------------------
echo    [1] Windows 10 or 11 (64-bit), internet and about 15 GB of free space
echo    [2] Your Soulcalibur IV (Xbox 360) disc in a folder: either the .iso
echo        image, or the files already extracted (default.xex, bgm.afs...)
echo    [3] The game's title update 2, copied from YOUR Xbox 360:
echo        the default.xexp file, in that same folder
echo    [4] If your default.xex is not patched yet: xextool.exe in the same
echo        folder (the installer applies the patch for you)
echo.
echo   --------------------------------------------------------------------------------
echo    WHAT HAPPENS NEXT:
echo   --------------------------------------------------------------------------------
echo    1. Installs everything it needs (Git, CMake, LLVM, Visual Studio Build
echo       Tools, Visual C++ runtime). Windows asks for permission: accept them.
echo    2. You pick the game folder (an .iso there is extracted for you).
echo       Use a folder outside OneDrive, on a drive with 12 GB free or more.
echo    3. Recompiles and builds everything: 30 minutes to 2 hours. Keep the PC on.
echo    4. Allows the game through Windows Firewall (one more permission) and
echo       creates the "SCIV Online" shortcut on your Desktop. Done!
echo.
echo   Project: https://github.com/%REPO%
echo.
set "OK="
set /p "OK=  All set? Type Y to start (or N to quit): "
if /i not "%OK%"=="Y" (
  echo.
  echo   No problem. Get the game folder ready and run this file again.
  timeout /t 4 >nul
  exit /b 0
)

cls
color 07
echo.
echo  Downloading SCIV Online (github.com/%REPO%)...
if not exist "%DEST%" mkdir "%DEST%"
curl -L --fail -s -S -o "%DEST%\sciv-online.zip" "https://codeload.github.com/%REPO%/zip/refs/heads/main"
if errorlevel 1 (echo ERROR: download failed. Check your internet connection and try again. & pause & exit /b 1)
if exist "%DEST%\repo" rmdir /s /q "%DEST%\repo"
mkdir "%DEST%\repo"
tar -xf "%DEST%\sciv-online.zip" -C "%DEST%\repo"
if errorlevel 1 (echo ERROR: could not extract the package. & pause & exit /b 1)
set "R="
for /d %%d in ("%DEST%\repo\*") do set "R=%%d"
if not exist "%R%\installer\INSTALL-SCIV-ONLINE.bat" (echo ERROR: incomplete package. & pause & exit /b 1)
call "%R%\installer\INSTALL-SCIV-ONLINE.bat"

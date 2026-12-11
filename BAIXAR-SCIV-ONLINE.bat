@echo off
setlocal EnableExtensions
title SCIV Online - download
:: =============================================================================
::  SCIV Online - Soulcalibur IV (Xbox 360) recompilado para PC, com online.
::  Este arquivo baixa o projeto do GitHub e abre o instalador.
::  Voce precisa da SUA copia do jogo (arquivos do disco + patch 2).
::  Projeto: https://github.com/antonioassub-del/sciv-online
:: =============================================================================
set "REPO=antonioassub-del/sciv-online"
set "DEST=%USERPROFILE%\SCIV-Online-instalador"
echo.
echo  Baixando o SCIV Online (github.com/%REPO%)...
if not exist "%DEST%" mkdir "%DEST%"
curl -L --fail -s -S -o "%DEST%\sciv-online.zip" "https://codeload.github.com/%REPO%/zip/refs/heads/main"
if errorlevel 1 (echo ERRO no download. Confira a internet e tente de novo. & pause & exit /b 1)
if exist "%DEST%\repo" rmdir /s /q "%DEST%\repo"
mkdir "%DEST%\repo"
tar -xf "%DEST%\sciv-online.zip" -C "%DEST%\repo"
if errorlevel 1 (echo ERRO ao extrair. & pause & exit /b 1)
set "R="
for /d %%d in ("%DEST%\repo\*") do set "R=%%d"
if not exist "%R%\instalador\INSTALAR-SCIV-ONLINE.bat" (echo ERRO: pacote incompleto. & pause & exit /b 1)
call "%R%\instalador\INSTALAR-SCIV-ONLINE.bat"

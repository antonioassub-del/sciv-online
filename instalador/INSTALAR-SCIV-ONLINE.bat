@echo off
setlocal EnableExtensions EnableDelayedExpansion
title SCIV Online - instalador
:: =============================================================================
::  SCIV Online - instalador
::
::  Monta o Soulcalibur IV (Xbox 360) recompilado para PC, com online, a partir
::  da SUA copia do jogo. Este repositorio nao traz nenhum arquivo do jogo:
::  o instalador baixa o projeto base (recomp do FluffyQuack), aplica as nossas
::  mudancas (patches\sciv-online.patch), recompila o seu default.xex e compila
::  tudo no seu PC.
::
::  Precisa de: Windows 10/11 64 bits, ~15 GB livres (ferramentas + compilacao),
::  internet, e a pasta do jogo extraida do disco + patch (title update) aplicado.
:: =============================================================================

set "PAUSA=pause"
if defined SCIV_NOPAUSE set "PAUSA=rem"
set "REPO=%~dp0.."
for %%i in ("%REPO%") do set "REPO=%%~fi"
set "BASE_URL=https://github.com/FluffyQuack/rexglue-SoulCaliburIV.git"
set "XEX_SHA1_ORIGINAL=a53f830cd5fadaafd48988b8ff1529ebf7649796"

if not exist "%REPO%\patches\BASE_COMMIT.txt" (echo ERRO: patches\BASE_COMMIT.txt nao encontrado. Baixe o repositorio completo. & %PAUSA% & exit /b 1)
if not exist "%REPO%\patches\sciv-online.patch" (echo ERRO: patches\sciv-online.patch nao encontrado. & %PAUSA% & exit /b 1)
set /p BASE_COMMIT=<"%REPO%\patches\BASE_COMMIT.txt"
set /p XEX_SHA1=<"%REPO%\instalador\default.xex.sha1"
set "XEX_SHA1=%XEX_SHA1: =%"

echo.
echo  =========================================================
echo    SCIV Online - instalador
echo  =========================================================
echo   1. Instala as ferramentas de compilacao (uma vez so)
echo   2. Confere a sua copia do jogo
echo   3. Recompila e compila o jogo no seu PC (30 min a 2 h)
echo   4. Cria os atalhos JOGAR-ONLINE e INICIAR-SERVIDOR
echo  =========================================================
echo.

:: ---------------------------------------------------------------- 1. ferramentas
echo [1/4] Ferramentas de compilacao...
call :ferramentas
if errorlevel 1 (%PAUSA% & exit /b 1)

:: ---------------------------------------------------------------- 2. pasta do jogo
echo.
echo [2/4] Escolha a pasta do jogo (onde esta o default.xex)...
set "GAME=%SCIV_GAME%"
if not defined GAME for /f "usebackq delims=" %%p in (`powershell -NoProfile -STA -Command "Add-Type -AssemblyName System.Windows.Forms; $d = New-Object System.Windows.Forms.FolderBrowserDialog; $d.Description = 'Pasta do Soulcalibur IV (onde esta o default.xex)'; if ($d.ShowDialog() -eq 'OK') { $d.SelectedPath }"`) do set "GAME=%%p"
if not defined GAME (
  set /p "GAME=Caminho da pasta do jogo: "
)
if not exist "%GAME%\default.xex" (echo ERRO: nao achei default.xex em "%GAME%". & %PAUSA% & exit /b 1)

call :sha1 "%GAME%\default.xex" H
if /i "!H!"=="%XEX_SHA1_ORIGINAL%" (
  echo     default.xex sem o patch. Aplicando o patch do jogo...
  if not exist "%GAME%\default.xexp" (
    echo ERRO: falta o patch do jogo ^(default.xexp^). Extraia o title update do
    echo seu Xbox 360 para a pasta do jogo e rode o instalador de novo.
    %PAUSA% & exit /b 1
  )
  if not exist "%GAME%\xextool.exe" (
    echo ERRO: coloque o xextool.exe na pasta do jogo para aplicar o patch.
    %PAUSA% & exit /b 1
  )
  if not exist "%GAME%\default.xex.original" copy /y "%GAME%\default.xex" "%GAME%\default.xex.original" >nul
  pushd "%GAME%"
  xextool.exe -p default.xexp default.xex
  popd
  call :sha1 "%GAME%\default.xex" H
)
if /i not "!H!"=="%XEX_SHA1%" (
  echo ERRO: o seu default.xex e de outra versao.
  echo   o seu:    !H!
  echo   esperado: %XEX_SHA1%  ^(Xbox 360, com o patch 2^)
  %PAUSA% & exit /b 1
)
echo     Copia do jogo conferida.

set "SERVER=127.0.0.1:36000"
if exist "%REPO%\servidor-padrao.txt" set /p SERVER=<"%REPO%\servidor-padrao.txt"
set "GAMERTAG=%SCIV_GAMERTAG%"
if defined SCIV_SERVER (
  set "SERVER=%SCIV_SERVER%"
) else (
  echo.
  echo Endereco do servidor de partidas.
  set "SERVER_IN="
  set /p "SERVER_IN=Enter para usar !SERVER!, ou digite outro: "
  if defined SERVER_IN set "SERVER=!SERVER_IN!"
  set /p "GAMERTAG=Seu nome no online (Enter = nome do usuario do Windows): "
)

:: ---------------------------------------------------------------- 3. compilacao
set "W=%GAME%\_sciv_online"
set "LOG=%W%\instalacao.log"
if not exist "%W%" mkdir "%W%"
echo.
echo [3/4] Compilando. Acompanhe em:
echo     %LOG%
echo     (pode levar de 30 minutos a 2 horas na primeira vez)
call :build > "%LOG%" 2>&1
if errorlevel 1 (
  echo.
  echo FALHOU a compilacao. Veja o final de:
  echo     %LOG%
  %PAUSA% & exit /b 1
)

:: ---------------------------------------------------------------- 4. instalar
echo.
echo [4/4] Instalando na pasta do jogo...
if exist "%GAME%\sciv.exe" if not exist "%GAME%\antes-sciv-online\sciv.exe" (
  mkdir "%GAME%\antes-sciv-online" 2>nul
  copy /y "%GAME%\sciv.exe" "%GAME%\antes-sciv-online\" >nul
  if exist "%GAME%\rexruntime.dll" copy /y "%GAME%\rexruntime.dll" "%GAME%\antes-sciv-online\" >nul
)
copy /y "%W%\src\sciv\out\build\win-amd64-release\sciv.exe" "%GAME%\" >nul || goto falha_copia
copy /y "%W%\sdk\bin\rexruntime.dll" "%GAME%\" >nul || goto falha_copia
copy /y "%W%\sdk\bin\TracyClient.dll" "%GAME%\" >nul || goto falha_copia
copy /y "%W%\sciv-server.exe" "%GAME%\" >nul || goto falha_copia
:: o launcher pode estar aberto (atualizacao pelo proprio launcher): renomeia o antigo
if exist "%GAME%\SCIV-Online.exe" (
  del /f /q "%GAME%\SCIV-Online.old.exe" >nul 2>&1
  move /y "%GAME%\SCIV-Online.exe" "%GAME%\SCIV-Online.old.exe" >nul
)
copy /y "%W%\SCIV-Online.exe" "%GAME%\" >nul || goto falha_copia
if exist "%REPO%\VERSION.txt" copy /y "%REPO%\VERSION.txt" "%W%\installed-version.txt" >nul
if exist "%REPO%\repo-url.txt" copy /y "%REPO%\repo-url.txt" "%W%\repo-url.txt" >nul
powershell -NoProfile -Command "$s=(New-Object -ComObject WScript.Shell).CreateShortcut([Environment]::GetFolderPath('Desktop')+'\SCIV Online.lnk'); $s.TargetPath='%GAME%\SCIV-Online.exe'; $s.WorkingDirectory='%GAME%'; $s.Save()" >nul 2>&1

:: Configuracao do online (mantem o resto do sciv.toml)
if exist "%GAME%\sciv.toml" (
  findstr /v /i /b /c:"online_server" /c:"online_gamertag" /c:"online_instance" "%GAME%\sciv.toml" > "%W%\sciv.toml.tmp"
) else (
  type nul > "%W%\sciv.toml.tmp"
)
>> "%W%\sciv.toml.tmp" echo # SCIV Online
>> "%W%\sciv.toml.tmp" echo online_server = "%SERVER%"
>> "%W%\sciv.toml.tmp" echo online_gamertag = "%GAMERTAG%"
move /y "%W%\sciv.toml.tmp" "%GAME%\sciv.toml" >nul

(
  echo @echo off
  echo cd /d "%%~dp0"
  echo start "" sciv.exe
) > "%GAME%\JOGAR-ONLINE.bat"
(
  echo @echo off
  echo :: Servidor de partidas do SCIV Online. Deixe aberto enquanto joga.
  echo :: Sessoes abertas: http://127.0.0.1:36000/
  echo cd /d "%%~dp0"
  echo title SCIV Online - servidor
  echo sciv-server.exe 36000
  echo pause
) > "%GAME%\INICIAR-SERVIDOR.bat"

echo.
echo  =========================================================
echo   PRONTO!
echo   - Launcher:  atalho "SCIV Online" na Area de Trabalho
echo   - Jogar:     %GAME%\JOGAR-ONLINE.bat
echo   - Servidor:  %GAME%\INICIAR-SERVIDOR.bat
echo     ^(so quem hospeda o servidor precisa abrir^)
echo   - Servidor configurado: %SERVER%
echo  =========================================================
if not defined SCIV_NOPAUSE start "" "%GAME%\SCIV-Online.exe"
%PAUSA%
exit /b 0

:falha_copia
echo ERRO ao copiar os arquivos. Feche o jogo se estiver aberto e rode de novo.
%PAUSA%
exit /b 1

:: =============================================================================
:sha1
:: %1 = arquivo, %2 = variavel de saida
set "%~2="
for /f "skip=1 delims=" %%h in ('certutil -hashfile "%~1" SHA1') do (
  if not defined %~2 set "%~2=%%h"
)
set "%~2=!%~2: =!"
exit /b 0

:: =============================================================================
:ferramentas
set "PATH=%ProgramFiles%\LLVM\bin;%ProgramFiles%\CMake\bin;%ProgramFiles%\Git\cmd;%LOCALAPPDATA%\Microsoft\WinGet\Links;%PATH%"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "FALTA="
where git >nul 2>&1 || set "FALTA=!FALTA! Git.Git"
where cmake >nul 2>&1 || set "FALTA=!FALTA! Kitware.CMake"
where ninja >nul 2>&1 || set "FALTA=!FALTA! Ninja-build.Ninja"
where clang++ >nul 2>&1 || set "FALTA=!FALTA! LLVM.LLVM"
set "TEMVS="
if exist "%VSWHERE%" (
  for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "TEMVS=1"
)
if not defined FALTA if defined TEMVS (echo     Ferramentas ja instaladas. & exit /b 0)
winget --version >nul 2>&1 || (echo ERRO: winget nao encontrado. Atualize o "Instalador de Aplicativo" na Microsoft Store. & exit /b 1)
if defined FALTA echo     Vai instalar:%FALTA%
if not defined TEMVS echo     + Visual Studio 2022 Build Tools ^(~8 GB, o mais demorado^)
echo     O Windows vai pedir permissao de administrador para cada instalador.
for %%p in (%FALTA%) do (
  winget install -e --id %%p --accept-package-agreements --accept-source-agreements
)
if not defined TEMVS (
  winget install -e --id Microsoft.VisualStudio.2022.BuildTools --accept-package-agreements --accept-source-agreements --override "--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --add Microsoft.VisualStudio.Component.VC.Tools.x86.x64 --add Microsoft.VisualStudio.Component.Windows11SDK.22621 --includeRecommended"
)
where git >nul 2>&1 || (echo ERRO: Git nao instalou. Reinicie o PC e rode o instalador de novo. & exit /b 1)
where cmake >nul 2>&1 || (echo ERRO: CMake nao instalou. Reinicie o PC e rode o instalador de novo. & exit /b 1)
where ninja >nul 2>&1 || (echo ERRO: Ninja nao instalou. Reinicie o PC e rode o instalador de novo. & exit /b 1)
where clang++ >nul 2>&1 || (echo ERRO: LLVM nao instalou. Reinicie o PC e rode o instalador de novo. & exit /b 1)
exit /b 0

:: =============================================================================
:build
echo === %date% %time% inicio
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo ERRO: Visual Studio Build Tools nao encontrado & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" || exit /b 1

echo === projeto base %BASE_COMMIT%
if not exist "%W%\src\.git" (
  git clone "%BASE_URL%" "%W%\src" || exit /b 1
)
pushd "%W%\src"
git fetch origin || exit /b 1
git checkout -f %BASE_COMMIT% || exit /b 1
:: limpa arquivos novos de uma instalacao anterior (o patch cria alguns)
git clean -fdq -- src include sciv/src
git submodule update --init --recursive || exit /b 1
powershell -NoProfile -ExecutionPolicy Bypass -File "%REPO%\instalador\fix-symlinks.ps1" -Repo "%W%\src" || exit /b 1

echo === patch do SCIV Online
git apply --whitespace=nowarn "%REPO%\patches\sciv-online.patch" || exit /b 1

echo === sua copia do jogo
if not exist "Assets\SCIV" mkdir "Assets\SCIV"
copy /y "%GAME%\default.xex" "Assets\SCIV\default.xex" || exit /b 1

echo === runtime ReXGlue
cmake --preset win-amd64 -DCMAKE_INSTALL_PREFIX="%W%\sdk" || exit /b 1
cmake --build out/build/win-amd64 --target install || exit /b 1

echo === recompilacao do default.xex
pushd sciv
"%W%\sdk\bin\rexglue.exe" -f codegen sciv_manifest.toml < nul || exit /b 1
echo === compilacao do jogo
cmake --preset win-amd64-release -DCMAKE_PREFIX_PATH="%W%\sdk" || exit /b 1
cmake --build --preset win-amd64-release || exit /b 1
popd
popd

echo === servidor de partidas
clang++ -std=c++17 -O2 -I "%W%\src\thirdparty\inja\third_party\include\nlohmann" "%REPO%\server\sciv_server.cpp" -o "%W%\sciv-server.exe" -lws2_32 || exit /b 1
echo === launcher
set "IMG=%W%\src\thirdparty\imgui"
clang++ -std=c++17 -O2 -DUNICODE -D_UNICODE -I "%IMG%" -I "%IMG%\backends" -I "%REPO%\launcher" -I "%W%\src\thirdparty\inja\third_party\include\nlohmann" "%REPO%\launcher\launcher.cpp" "%REPO%\launcher\platform_win32.cpp" "%IMG%\imgui.cpp" "%IMG%\imgui_draw.cpp" "%IMG%\imgui_tables.cpp" "%IMG%\imgui_widgets.cpp" "%IMG%\backends\imgui_impl_win32.cpp" "%IMG%\backends\imgui_impl_dx11.cpp" -o "%W%\SCIV-Online.exe" -ld3d11 -ldxgi -ld3dcompiler -ldwmapi -lwinhttp -luser32 -lgdi32 -lshell32 -lole32 -Wl,/SUBSYSTEM:WINDOWS || exit /b 1
echo === %date% %time% fim
exit /b 0

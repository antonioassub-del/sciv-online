@echo off
:: Compatibility: older launchers and download scripts call this path.
:: The installer now lives in installer\INSTALL-SCIV-ONLINE.bat
call "%~dp0..\installer\INSTALL-SCIV-ONLINE.bat" %*
exit /b %errorlevel%

@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install_carplay.ps1" %*
exit /b %ERRORLEVEL%

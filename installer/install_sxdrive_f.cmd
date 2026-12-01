@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install_sxdrive.ps1" -Series F %*
exit /b %ERRORLEVEL%

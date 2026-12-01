@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install_sxdrive.ps1" %*
exit /b %ERRORLEVEL%

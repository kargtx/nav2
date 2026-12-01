@echo off
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0reboot_hu.ps1" %*
exit /b %ERRORLEVEL%

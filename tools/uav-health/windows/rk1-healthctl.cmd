@echo off
rem Runs rk1-healthctl.ps1 without changing the PowerShell execution policy of this PC.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0rk1-healthctl.ps1" %*
exit /b %ERRORLEVEL%

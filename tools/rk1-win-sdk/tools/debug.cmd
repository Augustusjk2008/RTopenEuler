@echo off
rem Runs debug.ps1 without changing the PowerShell execution policy of this PC.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0debug.ps1" %*
exit /b %ERRORLEVEL%

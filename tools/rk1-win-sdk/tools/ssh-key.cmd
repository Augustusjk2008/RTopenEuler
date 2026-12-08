@echo off
rem Runs ssh-key.ps1 without changing the PowerShell execution policy of this PC.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0ssh-key.ps1" %*
exit /b %ERRORLEVEL%

@echo off
rem Runs check-binary.ps1 without changing the PowerShell execution policy of this PC.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0check-binary.ps1" %*
exit /b %ERRORLEVEL%

@echo off
rem Runs build.ps1 without changing the PowerShell execution policy of this PC.
rem   build.bat debug | release | clean
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0build.ps1" %*
exit /b %ERRORLEVEL%

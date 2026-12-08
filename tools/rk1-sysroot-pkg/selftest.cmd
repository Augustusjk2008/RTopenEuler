@echo off
rem Runs selftest.ps1 without changing the PowerShell execution policy of this PC.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0selftest.ps1" %*
set "RK1_CODE=%ERRORLEVEL%"
rem Keep the window open when started by double-clicking (the command line then names this file).
if not "%~1"=="" goto done
echo %CMDCMDLINE% | findstr /i /c:"%~nx0" >nul && pause
:done
exit /b %RK1_CODE%

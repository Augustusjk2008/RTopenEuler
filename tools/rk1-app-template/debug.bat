@echo off
rem Runs debug.ps1 without changing the PowerShell execution policy of this PC.
rem   debug.bat          build Debug, deploy, start gdbserver and show the program's output here;
rem                      then press F5 in VS Code (configuration ending in the already-started note)
rem   debug.bat run      build Release, deploy and run it
rem Other debug.ps1 options may follow, for example: debug.bat -RemoteHost 192.168.137.101
setlocal
set "RK1_MODE=-ForegroundGdbserver"
if /I "%~1"=="run" (
    set "RK1_MODE=-Run"
    shift
)
set "RK1_ARGS="
:args
if "%~1"=="" goto go
set "RK1_ARGS=%RK1_ARGS% %1"
shift
goto args
:go
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0debug.ps1" %RK1_MODE% %RK1_ARGS%
set "RK1_CODE=%ERRORLEVEL%"
endlocal & exit /b %RK1_CODE%

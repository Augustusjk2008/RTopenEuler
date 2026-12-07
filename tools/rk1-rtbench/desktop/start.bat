@echo off
chcp 65001 >nul
rem RK1 real-time bench: first run creates a private Python environment and installs paramiko.
setlocal
cd /d "%~dp0"
where py >nul 2>nul && (set PY=py -3) || (set PY=python)
if not exist ".venv\Scripts\python.exe" (
  echo 正在创建运行环境（仅第一次）……
  %PY% -m venv .venv || goto :fail
  ".venv\Scripts\python.exe" -m pip install --upgrade pip >nul
  ".venv\Scripts\python.exe" -m pip install -r requirements.txt || goto :fail
)
".venv\Scripts\python.exe" rk1_rtbench.py %*
goto :eof
:fail
echo.
echo 安装失败。请确认已安装 Python 3.9 或更新版本（https://www.python.org/downloads/ ，安装时勾选 Add python.exe to PATH），并能访问 pip 软件源。
pause

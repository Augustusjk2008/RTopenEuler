@echo off
rem Prepare the current cmd window for command-line builds:  call D:\tc\rk1-sysroot\env.cmd
set "RK1_SYSROOT=%~dp0"
set "RK1_SYSROOT=%RK1_SYSROOT:~0,-1%"
set "PATH=%RK1_SYSROOT%\tools;%PATH%"
echo RK1_SYSROOT = %RK1_SYSROOT%
echo Examples:
echo   aarch64-none-linux-gnu-gcc "@%RK1_SYSROOT%\rk1-c.rsp" -O2 hello.c -o hello
echo   aarch64-none-linux-gnu-g++ "@%RK1_SYSROOT%\rk1-cxx.rsp" -std=c++17 -O2 -pthread hello.cpp -o hello
echo   cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE="%RK1_SYSROOT%\rk1-toolchain.cmake"

#!/bin/bash
# The cmake commands build.ps1 runs, with the Windows tools (Wine); D: as on the user's PC.
set -u
export WINEPREFIX=/home/wine/p-pkg WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml="
wineboot -i >/dev/null 2>&1
ln -sfn /mnt/d "$WINEPREFIX/dosdevices/d:"
TC='D:\Program Files (x86)\Arm GNU Toolchain aarch64-none-linux-gnu\11.3 rel1'
export WINEPATH="$TC;D:\\cmake\\bin"
# build.ps1 sets RK1_ARM_TOOLCHAIN to the folder of the gcc it found (the bin folder).
export RK1_ARM_TOOLCHAIN="$TC\\bin"
PKG='D:\tc\rk1-sysroot'; P='D:\work\base'
status=0
step() { local t=$1; shift; echo "== $t"; if "$@"; then echo "   ok"; else echo "   FAILED ($?)"; status=1; fi; }
cm() { wine 'D:\cmake\bin\cmake.exe' "$@"; }
for cfg in Debug Release; do
  step "Ninja $cfg: configure" cm -S "$P" -B "$P\\build\\aarch64\\app\\$cfg" -G Ninja "-DCMAKE_MAKE_PROGRAM=$PKG\\tools\\ninja.exe" \
       "-DCMAKE_TOOLCHAIN_FILE=$PKG\\rk1-toolchain.cmake" "-DCMAKE_BUILD_TYPE=$cfg" -DRK1_PROJECT_NAME=rk1_app
  step "Ninja $cfg: build" cm --build "$P\\build\\aarch64\\app\\$cfg" -j 4
done
step "MinGW Makefiles Debug: configure" cm -S "$P" -B "$P\\build\\aarch64\\app\\mk-Debug" -G 'MinGW Makefiles' '-DCMAKE_MAKE_PROGRAM=D:\make\mingw32-make.exe' \
     "-DCMAKE_TOOLCHAIN_FILE=$PKG\\rk1-toolchain.cmake" -DCMAKE_BUILD_TYPE=Debug -DRK1_PROJECT_NAME=rk1_app
step "MinGW Makefiles Debug: build" cm --build "$P\\build\\aarch64\\app\\mk-Debug" -j 4
step "gcc.exe + rk1-c.rsp: kernel header (5.10) test" wine "$TC\\bin\\aarch64-none-linux-gnu-gcc.exe" "@$PKG\\rk1-c.rsp" -O2 "$PKG\\tests\\kheaders.c" -o 'D:\work\kheaders'
step "sysroot selftest project (toolchain file, Ninja)" bash -c "wine 'D:\\cmake\\bin\\cmake.exe' -S '$PKG\\tests' -B 'D:\\work\\selftest' -G Ninja '-DCMAKE_MAKE_PROGRAM=$PKG\\tools\\ninja.exe' '-DCMAKE_TOOLCHAIN_FILE=$PKG\\rk1-toolchain.cmake' -DCMAKE_BUILD_TYPE=Release && wine 'D:\\cmake\\bin\\cmake.exe' --build 'D:\\work\\selftest'"
grep -E '^CMAKE_(C|CXX)_COMPILER:' /mnt/d/work/base/build/aarch64/app/Debug/CMakeCache.txt
wineserver -k 2>/dev/null; rm -rf "$WINEPREFIX"
exit $status

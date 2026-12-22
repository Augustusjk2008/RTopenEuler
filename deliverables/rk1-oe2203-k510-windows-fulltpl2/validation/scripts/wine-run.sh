#!/bin/bash
# wine-run.sh SCRIPT LOG: run SCRIPT in the Wine container; drive D: is wine/d, with the Windows Arm GNU Toolchain and CMake in place
cd "$(dirname "$0")" || exit 1; R=$PWD/../..; ARM=$(ls -d $R/arm-gnu-11.3/windows/*mingw*); CM=$(ls -d $R/winsdk-inputs/cmake-win/cmake-*-windows-x86_64)
docker run --rm --network none -v "$PWD/wine/d":/mnt/d -v "$ARM":"/mnt/d/Program Files (x86)/Arm GNU Toolchain aarch64-none-linux-gnu/11.3 rel1":ro -v "$CM":/mnt/d/cmake:ro \
  -v "$PWD/wine-home":/home/wine -v "$PWD/$1":/run.sh:ro --user "$(id -u):$(id -g)" -e HOME=/home/wine rk1-wine-test:20261203 bash /run.sh > "$2" 2>&1; echo "$1: exit $?, warnings $(grep -ci 'warning:\|CMake Warning' "$2")"; grep -E "^==|   (ok|FAILED)" "$2" | paste - - | cut -c1-120

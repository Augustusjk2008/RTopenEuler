# env.sh [CMAKE_BIN_DIR]: PATH as on a user's PC: Arm GNU 11.3, CMake, Ninja
R=$REPO; ARM=$(ls -d $R/tmp/arm-gnu-11.3/linux/*/bin)
export PATH=$ARM:${1:-$R/tmp/winsdk-inputs/cmake-only}:$R/tmp/winsdk-inputs/ninja/linux:/usr/bin:/bin:/usr/sbin
export RK1_SYSROOT=$R/tmp/mbddf-1.2.0/sp/install/rk1-sysroot
PWSH=$R/tmp/winsdk-inputs/pwsh/bin/pwsh; unset DISPLAY

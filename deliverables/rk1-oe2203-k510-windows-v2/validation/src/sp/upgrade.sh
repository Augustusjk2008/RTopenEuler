#!/bin/bash
# upgrade.sh OLD_PKG NEW_PKG PROJECT [CMAKE_BIN]: replace the sysroot package under an existing project; which objects are rebuilt?
W=$REPO/tmp/mbddf-1.2.0; . $W/sp/env.sh "$4"; D=$(mktemp -d $W/sp/up-XXXX); export RK1_SYSROOT=$D/rk1-sysroot
n() { echo "$1: exit $2, objects built: $(grep -c 'Building C' $D/b.log), linked: $(grep -c 'Linking' $D/b.log), warnings: $(grep -ci 'warning' $D/b.log)"; }
cp -a $3 $D/proj; rm -rf $D/proj/build; cp -a $1 $RK1_SYSROOT; cd $D/proj; echo "CMake $(cmake --version | sed -n '1s/.* //p')"
$PWSH -NoProfile -File ./build.ps1 release > $D/b.log 2>&1; n "previous package" $?
rm -rf $RK1_SYSROOT; cp -a $2 $RK1_SYSROOT; find $RK1_SYSROOT -exec touch -d '2026-12-22 00:00' {} +   # dates as unpacked on Windows: those in the zip
$PWSH -NoProfile -File ./build.ps1 release > $D/b.log 2>&1; n "package replaced" $?
$PWSH -NoProfile -File ./build.ps1 release > $D/b.log 2>&1; n "built again" $?
# the same with makefiles
G=$D/proj/build/mk; mk() { cmake -S . -B $G -G 'Unix Makefiles' -DCMAKE_TOOLCHAIN_FILE=$RK1_SYSROOT/rk1-toolchain.cmake -DCMAKE_BUILD_TYPE=Release -DRK1_PROJECT_NAME=rk1_app > $D/b.log 2>&1 && cmake --build $G -- -j4 >> $D/b.log 2>&1; }
rm -rf $RK1_SYSROOT; cp -a $1 $RK1_SYSROOT; mk; n "makefiles, previous package" $?
rm -rf $RK1_SYSROOT; cp -a $2 $RK1_SYSROOT; find $RK1_SYSROOT -exec touch -d '2026-12-22 00:00' {} +; mk; n "makefiles, package replaced" $?; mk; n "makefiles, built again" $?
rm -rf $D

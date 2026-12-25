#!/bin/bash
# pkgtest.sh PKG_DIR FULL_ZIP OUT: install the sysroot package as a user would, run setup and selftest, then build projects made from
# the new templates and unchanged projects made from the published ones (rk1-oe2203-k510-windows-v2, -fulltpl2). PowerShell 7 for Linux,
# the Linux version of Arm GNU Toolchain 11.3.rel1; two CMake versions.
R=$REPO; W=$R/tmp/mbddf-1.2.1; PKG=$(realpath $1) FULL=$(realpath $2); mkdir -p $3; OUT=$(realpath $3); cd $W
. sp/env.sh ""; SAVED=$PATH; rm -rf sp/install; mkdir -p sp/install; python3 -I -m zipfile -e $PKG/rk1-sysroot-oe2203sp3-k5.10.zip sp/install; cd sp/install/rk1-sysroot
{ echo "## syntax of the scripts"; $PWSH -NoProfile -Command 'Get-ChildItem -Filter *.ps1 -Recurse | ForEach-Object { $e=$null; [void][System.Management.Automation.Language.Parser]::ParseFile($_.FullName,[ref]$null,[ref]$e); "$($_.Name): $($e.Count) errors" }'
  echo "## setup.ps1"; $PWSH -NoProfile -File ./setup.ps1; echo "exit $?"; echo "## selftest.ps1"; $PWSH -NoProfile -File ./selftest.ps1; echo "exit $?"; } > $OUT/sysroot-selftest.log 2>&1
cd $W; ARMB=$(ls -d $R/tmp/arm-gnu-11.3/linux/*/bin); P=$W/sp/p; rm -rf $P; mkdir -p $P
unz() { local t; t=$(mktemp -d); python3 -I -m zipfile -e $1 $t; mv $t/* $2; rmdir $t; }
bash sp/make-proj.sh $PKG/rk1-app-template.zip $P/base $P/base/extra/inc $ARMB $W/sp/install/rk1-sysroot
bash sp/make-proj.sh $R/deliverables/rk1-oe2203-k510-windows-v2/rk1-app-template.zip $P/base-old $P/base-old/extra/inc $ARMB $W/sp/install/rk1-sysroot
unz $FULL $P/full; unz $R/deliverables/rk1-oe2203-k510-windows-fulltpl2/rk1-app-template-full.zip $P/full-old
cp -a $P/base $P/base-c313; cp -a $P/full $P/full-c313
b() { local n=$1 p=$2 c=$3; ( . sp/env.sh "$4"; cd $P/$p && $PWSH -NoProfile -File ./build.ps1 $c > $OUT/$n.log 2>&1; echo "$n: exit $?, warnings $(grep -ci 'warning:\|CMake Warning' $OUT/$n.log), checked $(grep -c '\[通过\]' $OUT/$n.log)" ); }
C313=$R/tmp/cmake-old/3.13.5/bin
(b base-debug base debug ""; b base-release base release "") & (b base-cmake-3.13.5-debug base-c313 debug $C313; b base-cmake-3.13.5-release base-c313 release $C313) & (b full-debug full debug ""; b full-release full release "") & wait
(b full-cmake-3.13.5-debug full-c313 debug $C313; b full-cmake-3.13.5-release full-c313 release $C313) & (b published-base-release base-old release ""; b published-full-release full-old release "") & wait

#!/bin/bash
# pkgtest.sh PKG_DIR FULL_ZIP OUT: install the sysroot package as a user would, run setup and selftest, then build projects made from
# the new templates and unchanged projects made from the published ones (rk1-oe2203-k510-windows-v2, -fulltpl2). PowerShell 7 for Linux,
# the Linux version of Arm GNU Toolchain 11.3.rel1; two CMake versions.
R=$REPO; W=$R/tmp/mbddf-1.2.2; PKG=$(realpath $1) FULL=$(realpath $2); mkdir -p $3; OUT=$(realpath $3); cd $W
. sp/env.sh ""; SAVED=$PATH; rm -rf sp/install; mkdir -p sp/install; python3 -I -m zipfile -e $PKG/rk1-sysroot-oe2203sp3-k5.10.zip sp/install; cd sp/install/rk1-sysroot
{ echo "## syntax of the scripts"; $PWSH -NoProfile -Command 'Get-ChildItem -Filter *.ps1 -Recurse | ForEach-Object { $e=$null; [void][System.Management.Automation.Language.Parser]::ParseFile($_.FullName,[ref]$null,[ref]$e); "$($_.Name): $($e.Count) errors" }'
  echo "## setup.ps1"; $PWSH -NoProfile -File ./setup.ps1; echo "exit $?"; echo "## selftest.ps1"; $PWSH -NoProfile -File ./selftest.ps1; echo "exit $?"; } > $OUT/sysroot-selftest.log 2>&1
cd $W; ARMB=$(ls -d $R/tmp/arm-gnu-11.3/linux/*/bin); P=$W/sp/p; rm -rf $P; mkdir -p $P

#!/bin/bash
# b.sh NAME PROJECT CONFIG [CMAKE_BIN]: the project's build.ps1; log in sp/build-NAME.log
cd $REPO/tmp/mbddf-1.2.1; name=$1 proj=$2 cfg=$3; . sp/env.sh "$4"
cd sp/$proj && $PWSH -NoProfile -File ./build.ps1 $cfg > ../build-$name.log 2>&1
echo "$name: exit $?, warnings $(grep -ci 'warning:\|CMake Warning' ../build-$name.log), checked $(grep -c '\[通过\]' ../build-$name.log)"

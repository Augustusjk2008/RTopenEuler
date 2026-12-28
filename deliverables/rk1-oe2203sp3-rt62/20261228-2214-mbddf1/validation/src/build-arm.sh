#!/bin/bash
# build-arm.sh SDK BUNDLE_1_2_2 BUNDLE_1_2_0 OUT: cross-build the board test programs of this folder and lay out OUT, the
# folder that board.sh runs in. The programs use only calls that both versions have: the library is chosen at run time.
set -e
SDK=$1 NEW=$2 OLD=$3 OUT=$4 HERE=$(cd "$(dirname "$0")" && pwd); rm -rf "$OUT"; mkdir -p "$OUT"
source "$SDK/environment-setup.sh"
one() { "$CXX" -std=c++20 -O2 "$1" -I"$NEW/include" -I"$HERE/logtest/fulltpl1-src" -L"$NEW/lib" -lMB_DDF -pthread -o "$OUT/$2" && "$STRIP" "$OUT/$2"; }
one $HERE/lock/lockstress.cpp lockstress & one $HERE/lock/contend.cpp contend & one $HERE/lock/pubtime.cpp pubtime & wait
one $HERE/stress/stress.cpp stress & one $HERE/stress/exitlog.cpp exitlog & one $HERE/unsub/unsub.cpp unsub & wait
one $HERE/poll0.cpp poll0 & one $HERE/race.cpp race & wait
one $HERE/killwait.cpp killwait & one $HERE/logtest/logtest.cpp logtest & "$CC" -O2 $HERE/lock/nopi.c -o "$OUT/nopi" & wait
"$CXX" -std=c++17 -O2 "$NEW/examples/hello_mbddf.cpp" -I"$NEW/include" -L"$NEW/lib" -lMB_DDF -pthread -o "$OUT/hello-direct"
B=$(mktemp -d); cmake -S "$NEW/examples" -B "$B" -DCMAKE_TOOLCHAIN_FILE="$SDK/rk1-toolchain.cmake" -DMB_DDF_DIR="$NEW/lib/cmake/MB_DDF" > /dev/null
cmake --build "$B" > /dev/null; cp "$B/hello_mbddf" "$OUT/"; rm -r "$B"
mkdir -p "$OUT/lib-1.2.0" "$OUT/lib-1.2.2" "$OUT/old"; cp "$OLD"/lib/libMB_DDF.so.1.2.0 "$OUT/lib-1.2.0/libMB_DDF.so.1"; cp "$NEW"/lib/libMB_DDF.so.1.2.2 "$OUT/lib-1.2.2/libMB_DDF.so.1"
cp "$HERE"/r64.ini "$HERE"/r1024.ini "$OUT/"; cp -r "$OLD/tests" "$OLD/etc" "$OUT/old/"; cp "$NEW.tar.gz" "$HERE/board.sh" "$OUT/"; ls "$OUT" | wc -l

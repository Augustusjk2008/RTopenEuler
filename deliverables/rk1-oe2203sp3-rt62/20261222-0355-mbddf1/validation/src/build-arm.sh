#!/bin/bash
# build-arm.sh SDK BUNDLE_1_2_0 BUNDLE_1_1_0 OUT: cross-build the board test programs of this folder.
# Every program that exists for both versions is built from the same source.
# fulltpl1-src/app_config.h is the message layout of the published template fulltpl1 (for nosum).
set -e
SDK=$1 NEW=$2 OLD=$3 OUT=$4 HERE=$(cd "$(dirname "$0")" && pwd); mkdir -p "$OUT"
KW=${KILLWAIT:-$HERE/killwait.cpp}
source "$SDK/environment-setup.sh"
one() { local v=$1 b=$2 src=$3 name=$4; "$CXX" -std=c++20 -O2 "$src" -I"$b/include" -I"$HERE/logtest/fulltpl1-src" -I"$HERE/fulltpl1-src" -L"$b/lib" -lMB_DDF -pthread -o "$OUT/$name-$v" && "$STRIP" "$OUT/$name-$v"; }
find_src() { find "$HERE" -maxdepth 2 -name "$1" | head -1; }
for p in logtest unsub; do one 1.1.0 "$OLD" "$(find_src $p.cpp)" $p & one 1.2.0 "$NEW" "$(find_src $p.cpp)" $p & done
one 1.1.0 "$OLD" "$KW" killwait & one 1.2.0 "$NEW" "$KW" killwait &
one 1.1.0 "$OLD" "$(find_src nosum.cpp)" nosum & one 1.2.0 "$NEW" "$(find_src stress.cpp)" stress & one 1.2.0 "$NEW" "$(find_src exitlog.cpp)" exitlog &
wait
# the bundle's example, once by hand (C++17) and once with its CMake project
"$CXX" -std=c++17 -O2 "$NEW/examples/hello_mbddf.cpp" -I"$NEW/include" -L"$NEW/lib" -lMB_DDF -pthread -o "$OUT/hello-direct"
B=$(mktemp -d); cmake -S "$NEW/examples" -B "$B" -DCMAKE_TOOLCHAIN_FILE="$SDK/rk1-toolchain.cmake" -DMB_DDF_DIR="$NEW/lib/cmake/MB_DDF" > /dev/null
cmake --build "$B" > /dev/null; cp "$B/hello_mbddf" "$OUT/"; rm -rf "$B"
ls "$OUT" | wc -l

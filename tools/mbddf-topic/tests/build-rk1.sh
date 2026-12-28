#!/bin/bash
# build-rk1.sh SDK MBDDF_BUNDLE OUT
#
# Builds the examples and the self-test for the RK1 board with the cross SDK (its environment-setup.sh) against an
# unpacked MB_DDF bundle (mb_ddf-<version>-rk1-aarch64: include/, lib/), into OUT (a folder outside this tree).
# One compiler at a time. Copy OUT to the board and run ./run_on_board.sh there (see that file).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); LIB=$(dirname "$HERE")
[ $# -eq 3 ] && [ -f "$1/environment-setup.sh" ] && [ -d "$2/include/MB_DDF" ] || { echo "usage: build-rk1.sh SDK MBDDF_BUNDLE OUT"; exit 2; }
SDK=$(cd "$1" && pwd); BUNDLE=$(cd "$2" && pwd); mkdir -p "$3"; OUT=$(cd "$3" && pwd)
case "$OUT/" in "$LIB"/*) echo "OUT must be outside $LIB"; exit 2;; esac
set +u; source "$SDK/environment-setup.sh"; set -u
FLAGS="-std=c++17 -O2 -Wall -Wextra -Werror -I$LIB/include -I$BUNDLE/include"
for program in state_writer state_reader state_standby_reader event_writer event_reader; do
  $CXX $FLAGS "$LIB/examples/$program.cpp" -L"$BUNDLE/lib" -lMB_DDF -pthread -o "$OUT/$program"
done
$CXX $FLAGS -I"$LIB/examples" "$HERE/topic_selftest.cpp" -L"$BUNDLE/lib" -lMB_DDF -pthread -o "$OUT/topic_selftest"
cp "$HERE/run_on_board.sh" "$OUT/"
chmod +x "$OUT/run_on_board.sh"
echo "built in $OUT: $(cd "$OUT" && ls | tr '\n' ' ')"

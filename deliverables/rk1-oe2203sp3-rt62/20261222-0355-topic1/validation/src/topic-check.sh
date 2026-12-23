#!/bin/bash
# topic-check.sh ZIP WORK [STEP...]: the checks of the released topic library package, on the unpacked package and
# with the release files it is used with. Strictly one after the other; compilers at most 3 at a time.
# Steps: unpack pc asan faults v110 cross kit   (default: all). The board run is topic-vm.sh.
set -u
ROOT=$REPO
ZIP=$(realpath "$1"); W=$(realpath -m "$2"); shift 2; mkdir -p "$W"
STEPS=${*:-unpack pc asan faults v110 cross kit}
export PATH=$ROOT/tmp/winsdk-inputs/cmake-venv/bin:$PATH JOBS=3
D=$ROOT/deliverables
P=$W/pkg/mbddf-topic-1.0.0
export MB_DDF_SOURCE=$W/mbddf-src/MB_DDF-1.2.0
BUNDLE=$W/bundle/mb_ddf-1.2.0-rk1-aarch64
SDK=$ROOT/tmp/rk1-sdk2-extract.29bm/rk1-sdk-20261128-0245-linux-x86_64
note() { echo "[$(date +%H:%M:%S)] $*"; }

for STEP in $STEPS; do case $STEP in
unpack)
  rm -rf "$W/pkg" "$W/mbddf-src" "$W/bundle"; mkdir -p "$W/pkg" "$W/mbddf-src" "$W/bundle"
  unzip -q "$ZIP" -d "$W/pkg" || exit 1
  tar -xzf $D/rk1-oe2203sp3-rt62/20261222-0355-mbddf1/MB_DDF-1.2.0-src.tar.gz -C "$W/mbddf-src" || exit 1
  tar -xzf $D/rk1-oe2203sp3-rt62/20261222-0355-mbddf1/mb_ddf-1.2.0-rk1-aarch64.tar.gz -C "$W/bundle" || exit 1
  sha256sum "$ZIP" > "$W/00-inputs.txt"
  (cd $D/rk1-oe2203sp3-rt62/20261222-0355-mbddf1 && sha256sum MB_DDF-1.2.0-src.tar.gz mb_ddf-1.2.0-rk1-aarch64.tar.gz) >> "$W/00-inputs.txt"
  (cd "$P" && find . -type f | sort | xargs sha256sum) >> "$W/00-inputs.txt"
  note "unpacked: $(find "$P" -type f | wc -l) files";;
pc)
  rm -rf "$W/pc"; timeout 1500 "$P/tests/run_tests.sh" "$W/pc" > "$W/01-pc.txt" 2>&1; echo "exit $?" >> "$W/01-pc.txt"
  note "pc: $(grep -c '\[ok\]' "$W/01-pc.txt") ok, $(grep -c UNEXPECTED "$W/01-pc.txt") unexpected, $(tail -1 "$W/01-pc.txt")";;
asan)
  rm -rf "$W/asan"; timeout 1500 "$P/tests/run_tests.sh" "$W/asan" --asan > "$W/02-pc-asan.txt" 2>&1; echo "exit $?" >> "$W/02-pc-asan.txt"
  note "asan: $(grep -c '\[ok\]' "$W/02-pc-asan.txt") ok, $(grep -c UNEXPECTED "$W/02-pc-asan.txt") unexpected, $(grep 'sanitizer reports' "$W/02-pc-asan.txt"), $(tail -1 "$W/02-pc-asan.txt")";;
faults)
  timeout 3000 "$P/tests/faults.sh" "$W/pc" > "$W/03-faults.txt" 2>&1; echo "exit $?" >> "$W/03-faults.txt"
  note "faults: $(grep -c ': noticed' "$W/03-faults.txt") noticed, $(grep -c 'NOT NOTICED\|does not compile' "$W/03-faults.txt") missed, $(tail -1 "$W/03-faults.txt")";;
v110)
  # the same test program with the headers and the library of MB_DDF 1.1.0 (host build of tmp/mbddf-1.2.0)
  V=$W/v110; rm -rf "$V"; mkdir -p "$V"; OLD=$ROOT/tmp/mbddf-1.2.0
  { g++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$P/include" -I"$P/examples" -I"$OLD/old-src/tools/mb_ddf" "$P/tests/topic_selftest.cpp" \
        -L"$OLD/native-old" -lMB_DDF -Wl,-rpath,"$OLD/native-old" -pthread -o "$V/topic_selftest" || exit 1
    echo "library: $(basename "$(readlink -f "$OLD/native-old/libMB_DDF.so.1")")"
    N=MB_DDF_SELFTEST_v110_$$
    printf '[dds]\nshared_memory_mib = 16\ndefault_topic_ring_kib = 64\n' > "$V/dds.ini"
    printf '[dds]\nshared_memory_mib = 1\ndefault_topic_ring_kib = 9\n' > "$V/small.ini"
    MB_DDF_SHM_NAME=/$N timeout 300 "$V/topic_selftest" "$V/dds.ini"; A=$?
    MB_DDF_SHM_NAME=/${N}_s timeout 60 "$V/topic_selftest" "$V/small.ini" small-ring; B=$?
    MB_DDF_SHM_NAME=/$N timeout 60 "$V/topic_selftest" "$V/dds.ini" stress-reader local://selftest/stress 4 > "$V/reader.txt" 2>&1 &
    R=$!; sleep 0.3
    MB_DDF_SHM_NAME=/$N timeout 60 "$V/topic_selftest" "$V/dds.ini" stress-writer local://selftest/stress 3; C=$?
    wait $R; E=$?; cat "$V/reader.txt"
    rm -f /dev/shm/$N* /dev/shm/sem.$N* /tmp/_$N.*
    echo "exit codes: self-test $A, small ring $B, writer $C, reader $E"
  } > "$W/04-mbddf-1.1.0.txt" 2>&1
  note "v110: $(grep -c '\[ok\]' "$W/04-mbddf-1.1.0.txt") ok, $(grep -c UNEXPECTED "$W/04-mbddf-1.1.0.txt") unexpected, $(tail -1 "$W/04-mbddf-1.1.0.txt")";;
cross)
  rm -rf "$W/rk1"; "$P/tests/build-rk1.sh" "$SDK" "$BUNDLE" "$W/rk1" > "$W/05-cross-build.txt" 2>&1; echo "exit $?" >> "$W/05-cross-build.txt"
  file "$W/rk1/topic_selftest" >> "$W/05-cross-build.txt"
  note "cross: $(tail -2 "$W/05-cross-build.txt" | head -1)";;
kit)
  # the toolchain file of the Windows packages (Arm GNU 11.3 + board headers), with the flags of the project template
  export RK1_ARM_TOOLCHAIN=$ROOT/tmp/arm-gnu-11.3/linux/arm-gnu-toolchain-11.3.rel1-x86_64-aarch64-none-linux-gnu
  mkdir -p "$W/kit"; : > "$W/06-windows-kit.txt"
  for KIT in "1.2.0 $ROOT/tmp/mbddf-1.2.0/sp/install/rk1-sysroot" "1.1.0 $ROOT/tmp/sp-test/install/rk1-sysroot"; do
    set -- $KIT
    for MODE in Debug Release; do
      B=$W/kit/$1-$MODE; rm -rf "$B"
      if [ $MODE = Debug ]; then FLAGS="-g -O0 -Wall -Wextra -pedantic -Werror"; else FLAGS="-O3 -DNDEBUG -Werror"; fi
      { echo "== sysroot package with MB_DDF $1 ($(grep -o '"date": "[0-9-]*"' "$2/manifest.json")), $MODE: $FLAGS"
        CXXFLAGS="$FLAGS" cmake -S "$P" -B "$B" -DCMAKE_TOOLCHAIN_FILE="$2/rk1-toolchain.cmake" -DCMAKE_BUILD_TYPE=Kit \
            -DMBDDF_TOPIC_BUILD_TESTS=ON -DMB_DDF_DIR="$2/sysroot/usr/local/lib/cmake/MB_DDF" > "$B.configure.log" 2>&1 &&
        cmake --build "$B" -j 3 > "$B.build.log" 2>&1
        echo "exit $?; warnings: $(grep -c -i warning "$B.build.log"); built: $(cd "$B" && ls topic_selftest state_writer state_reader event_demo 2>/dev/null | tr '\n' ' ')"
        file "$B/topic_selftest" | cut -d, -f1-2
      } >> "$W/06-windows-kit.txt" 2>&1
    done
  done
  note "kit: $(grep -c '^exit 0; warnings: 0; built: event_demo state_reader state_writer topic_selftest' "$W/06-windows-kit.txt") of 4 builds clean";;
*) echo "unknown step $STEP"; exit 2;;
esac; done

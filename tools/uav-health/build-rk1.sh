#!/usr/bin/env bash
# Cross-builds the component with the RK1 Linux SDK, checks it against the libraries of the board and packs the bundle.
#   build-rk1.sh SDK OUT
# SDK: the unpacked rk1-sdk-20261128-0245-linux-x86_64. OUT: a folder outside this source tree; its bundle is replaced.
# CMake 3.13 or newer from CMAKE or PATH; JOBS=N compilers at a time (default 3).
# The same sources and SDK give the same bytes, wherever the folders are.
set -Eeuo pipefail
umask 022
export LC_ALL=C TZ=UTC

SRC=$(cd -- "$(dirname -- "$0")" && pwd -P)
[[ $# -eq 2 ]] || { sed -n '2,6s/^# \{0,1\}//p' "$0" >&2; exit 2; }
fail() { echo "build-rk1.sh: $*" >&2; exit 1; }
SDK=$(cd -- "$1" && pwd -P)
[[ -f $SDK/rk1-toolchain.cmake && -d $SDK/sysroot ]] || fail "not an RK1 SDK: $SDK"
mkdir -p "$2"
OUT=$(cd -- "$2" && pwd -P)
[[ $OUT != / && $OUT/ != "$SRC"/* && $SRC/ != "$OUT"/* ]] || fail "OUT must be a folder of its own outside $SRC"
CMAKE=${CMAKE:-$(command -v cmake || true)}
[[ -n $CMAKE ]] || fail "no cmake in PATH; set CMAKE"
PREFIX=$SDK/toolchain/bin/aarch64-openeuler-linux-gnu-
VERSION=$(sed -n 's/^project(RK1_UAV_Health VERSION \([0-9.]*\).*/\1/p' "$SRC/CMakeLists.txt")
NAME=rk1-uav-health-$VERSION-rk1-aarch64
BUNDLE=$OUT/$NAME
DATE='2026-12-26 00:00:00'                       # of every file in the archive; tar complains about dates in the future

rm -rf "$OUT/build" "$BUNDLE" "$BUNDLE.tar.gz" "$OUT/SHA256SUMS"
"$CMAKE" -S "$SRC" -B "$OUT/build" -DCMAKE_TOOLCHAIN_FILE="$SDK/rk1-toolchain.cmake" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$BUNDLE" -DRK1_UAV_HEALTH_BUILD_TESTS=ON -DCMAKE_CXX_FLAGS=-Werror > "$OUT/cmake.log"
"$CMAKE" --build "$OUT/build" --parallel "${JOBS:-3}" > "$OUT/build.log" || { cat "$OUT/build.log" >&2; exit 1; }
"$CMAKE" --build "$OUT/build" --target install/strip >> "$OUT/build.log"
# Tests that can run on the board, next to the programs they test
install -d "$BUNDLE/tests"
for test in health_logic_test health_client_test; do
    "${PREFIX}strip" -o "$BUNDLE/tests/$test" "$OUT/build/$test"
    chmod 755 "$BUNDLE/tests/$test"
done
install -m 755 "$SRC/tests/board_test.py" "$BUNDLE/tests/"
install -m 755 "$SRC/packaging/install.sh" "$SRC/packaging/uninstall.sh" "$BUNDLE/"
install -m 644 "$SRC/README.md" "$BUNDLE/"

# ---- the board has glibc 2.34 and the C++ library of GCC 10.3
highest() { "${PREFIX}readelf" -VW "$1" | { grep -oE "\b$2_[0-9.]+" || true; } | sed "s/^$2_//" | sort -uV | tail -n 1; }
not_above() { [[ $(printf '%s\n%s\n' "${1:-0}" "$2" | sort -V | tail -n 1) == "$2" ]]; }
library=$BUNDLE/usr/local/lib64/libRK1_UAV_Health.so.$VERSION
for file in "$library" "$BUNDLE/usr/libexec/rk1-uav-healthd" "$BUNDLE/usr/bin/rk1-healthctl" "$BUNDLE"/tests/health_*_test; do
    "${PREFIX}readelf" -hW "$file" | grep -q 'Machine:.*AArch64' || fail "$file is not for AArch64"
    glibc=$(highest "$file" GLIBC) glibcxx=$(highest "$file" GLIBCXX) cxxabi=$(highest "$file" CXXABI)
    not_above "$glibc" 2.34 && not_above "$glibcxx" 3.4.28 && not_above "$cxxabi" 1.3.12 ||
        fail "$file needs GLIBC_$glibc GLIBCXX_$glibcxx CXXABI_$cxxabi; the board has 2.34, 3.4.28 and 1.3.12"
    needed=$("${PREFIX}readelf" -dW "$file" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | xargs)
    echo "$(basename "$file"): GLIBC_${glibc:-none} GLIBCXX_${glibcxx:-none}, needs $needed"
done
bash "$SRC/tests/check_library.sh" "$OUT/build/libRK1_UAV_Health.so.$VERSION" "$PREFIX"   # not stripped: with all names
for folder in "$SRC" "$OUT" "$SDK" "$HOME"; do
    ! grep -rlF -- "$folder" "$BUNDLE" || fail "the files above contain the path $folder"
done

# ---- what is in the bundle, and the archive
compiler=$("${PREFIX}g++" -dumpfullversion)
printf '{\n "name": "%s",\n "version": "%s",\n "protocol": %s,\n "soname": "%s",\n "architecture": "aarch64",\n "compiler": "GCC %s"\n}\n' \
    "$NAME" "$VERSION" "$(sed -n 's/^#define RK1_HEALTH_PROTOCOL_VERSION \([0-9]*\)u$/\1/p' "$SRC/include/rk1/uav_health_protocol.h")" \
    "$("${PREFIX}readelf" -dW "$library" | sed -n 's/.*SONAME.*\[\(.*\)\]/\1/p')" "$compiler" > "$BUNDLE/manifest.json"
(cd "$BUNDLE" && find . -type f ! -name SHA256SUMS -printf '%P\0' | sort -z | xargs -0 sha256sum > SHA256SUMS)
tar -C "$OUT" --sort=name --mtime="$DATE" --owner=0 --group=0 --numeric-owner --mode=u=rwX,go=rX --format=gnu -cf - "$NAME" |
    gzip -9n > "$BUNDLE.tar.gz"
(cd "$OUT" && sha256sum "$NAME.tar.gz" | tee SHA256SUMS)

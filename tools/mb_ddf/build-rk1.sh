#!/usr/bin/env bash
# Cross-build libMB_DDF.so and the board test suite with the RK1 SDK, check the result against the
# board's runtime libraries, and pack the board bundle.
#   ./build-rk1.sh /path/to/rk1-sdk-20261128-0245-linux-x86_64 /path/to/output-dir
# Needs CMake 3.16 or newer on the PC (pip install cmake also works).
set -euo pipefail
SRC=$(cd "$(dirname "$0")" && pwd)
SDK=$(cd "${1:?usage: build-rk1.sh <RK1 SDK dir> <output dir>}" && pwd)
OUT=${2:?usage: build-rk1.sh <RK1 SDK dir> <output dir>}
OUT=$(realpath -m "$OUT")
case "$OUT/" in
    "$SRC/"*) echo "build-rk1.sh: output directory must be outside $SRC" >&2; exit 2 ;;
esac
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
# shellcheck disable=SC1091
source "$SDK/environment-setup.sh"
command -v cmake >/dev/null || { echo "build-rk1.sh: CMake 3.16+ is required" >&2; exit 1; }

VERSION=$(sed -n 's/^project(MB_DDF VERSION \([0-9.]*\).*/\1/p' "$SRC/CMakeLists.txt")
MAJOR=${VERSION%%.*}
NAME=mb_ddf-$VERSION-rk1-aarch64
BUNDLE=$OUT/$NAME
rm -rf "$OUT/build" "$BUNDLE" "$BUNDLE.tar.gz"

cmake -S "$SRC" -B "$OUT/build" -DCMAKE_TOOLCHAIN_FILE="$SDK/rk1-toolchain.cmake" -DCMAKE_INSTALL_PREFIX="$BUNDLE"
JOBS=${JOBS:-3}
[[ $JOBS =~ ^[1-9][0-9]*$ ]] || { echo "build-rk1.sh: JOBS must be a positive integer" >&2; exit 2; }
cmake --build "$OUT/build" -j"$JOBS"
cmake --install "$OUT/build" --strip
# Unstripped copy, for symbolising crash dumps (gdb: symbol-file libMB_DDF.so.X.Y.Z.debug).
cp "$OUT/build/libMB_DDF.so.$VERSION" "$OUT/libMB_DDF.so.$VERSION.debug"

# ---- checks against the RK1 image (glibc 2.34, libstdc++ GLIBCXX_3.4.28)
lib=$BUNDLE/lib/libMB_DDF.so.$VERSION
fail() { echo "build-rk1.sh: $*" >&2; exit 1; }
"$READELF" -hW "$lib" | grep -q 'Machine:.*AArch64' || fail "$lib is not an AArch64 object"
"$READELF" -dW "$lib" | grep -q "SONAME.*\[libMB_DDF.so.$MAJOR\]" || fail "unexpected SONAME"
max_version() { "$READELF" -VW "$1" | grep -o "$2_[0-9.]*" | sed "s/^$2_//" | sort -uV | tail -1; }
le() { [ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | head -1)" = "$1" ]; }
for f in "$lib" "$BUNDLE/tests/mbddf_selftest" "$BUNDLE/tests/mbddf_perf"; do
    g=$(max_version "$f" GLIBC)
    x=$(max_version "$f" GLIBCXX)
    le "${g:-0}" 2.34 || fail "$f needs GLIBC_$g (board: 2.34)"
    le "${x:-0}" 3.4.28 || fail "$f needs GLIBCXX_$x (board: 3.4.28)"
    needed=$("$READELF" -dW "$f" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | tr '\n' ' ')
    echo "checked $(basename "$f"): GLIBC_${g:-none} GLIBCXX_${x:-none}; needs: $needed"
done
for t in mbddf_selftest mbddf_perf; do
    "$READELF" -dW "$BUNDLE/tests/$t" | grep -q 'RUNPATH.*\[\$ORIGIN/../lib\]' || fail "$t: RUNPATH is not \$ORIGIN/../lib"
    "$READELF" -dW "$BUNDLE/tests/$t" | grep -q "NEEDED.*\[libMB_DDF.so.$MAJOR\]" || fail "$t does not link libMB_DDF.so.$MAJOR"
done

tar -C "$OUT" --owner=0 --group=0 -czf "$BUNDLE.tar.gz" "$NAME"
(cd "$OUT" && sha256sum "$NAME.tar.gz" "libMB_DDF.so.$VERSION.debug" >"$NAME.sha256")
echo "bundle: $BUNDLE.tar.gz"
cat "$OUT/$NAME.sha256"

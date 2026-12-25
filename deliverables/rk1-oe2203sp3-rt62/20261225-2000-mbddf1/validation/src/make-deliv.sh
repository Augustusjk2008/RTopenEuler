#!/bin/bash
# make-deliv.sh: assemble deliverables/rk1-oe2203sp3-rt62/20261225-2000-mbddf1 (library 1.2.1) from
# out-final/, tools/mb_ddf, doc/ and val/, and check the source archive and the patch.
set -euo pipefail
ROOT=$REPO; W=$ROOT/tmp/mbddf-1.2.1; V=1.2.1; P=1.2.0; DATE='2026-12-25 00:00'
D=$ROOT/deliverables/rk1-oe2203sp3-rt62/20261225-2000-mbddf1; OLD=$ROOT/deliverables/rk1-oe2203sp3-rt62/20261222-0355-mbddf1
SDK=$ROOT/tmp/rk1-sdk2-extract.29bm/rk1-sdk-20261128-0245-linux-x86_64; N=mb_ddf-$V-rk1-aarch64
export PATH=$ROOT/tmp/winsdk-inputs/cmake-venv/bin:$PATH LC_ALL=C.UTF-8 TZ=Pacific/Auckland
T=$W/deliv; rm -rf "$T"; mkdir -p "$T/new/MB_DDF-$V" "$T/old" "$T/build" "$D/validation/src"
# ---- source tree: the files git tracks or would add, with fixed modes and times
cd "$ROOT/tools/mb_ddf"
git ls-files -co --exclude-standard -z | while IFS= read -r -d '' f; do [ ! -e "$f" ] || { mkdir -p "$T/new/MB_DDF-$V/$(dirname "$f")"; cp "$f" "$T/new/MB_DDF-$V/$f"; }; done
cd "$T/new"; find . -type d -exec chmod 755 {} +; find . -type f -exec chmod 644 {} +; find . -name '*.sh' -exec chmod 755 {} +
find . -exec touch -d "$DATE" {} +
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime="$DATE" -cf - "MB_DDF-$V" | gzip -9n > "$D/MB_DDF-$V-src.tar.gz"
# ---- patch against the delivered 1.2.0 source; it must turn that source into this one
tar -xzf "$OLD/MB_DDF-$P-src.tar.gz" -C "$T/old"; mv "$T/old/MB_DDF-$P" "$T/a"; cp -a "$T/new/MB_DDF-$V" "$T/b"
cd "$T"; diff -ruN a b > "$D/MB_DDF-$P-to-$V.patch" || [ $? = 1 ]
cp -a a check; (cd check && patch --binary -s -p1 < "$D/MB_DDF-$P-to-$V.patch"); diff -r check b; echo "patch: $P source + patch = $V source"
# ---- clean build from the source archive
tar -xzf "$D/MB_DDF-$V-src.tar.gz" -C "$T/build"; (cd "$T/build/MB_DDF-$V" && taskset -c 0-3 ./build-rk1.sh "$SDK" "$T/build/out" > "$T/build.log" 2>&1)
grep '^checked' "$T/build.log"
NM=$(. "$SDK/environment-setup.sh" > /dev/null; command -v "${CROSS_COMPILE}nm"); syms() { "$NM" -D --defined-only "$1" | awk '{print $2, $3}' | sort; }
syms "$T/build/out/$N/lib/libMB_DDF.so.$V" > "$T/s1"; syms "$W/out-final/$N/lib/libMB_DDF.so.$V" > "$T/s2"; [ "$(wc -l < "$T/s1")" -gt 300 ]; cmp "$T/s1" "$T/s2"; echo "clean build: the same $(wc -l < "$T/s1") exported symbols as the bundle"
# The log macros embed the source paths, so the addresses depend on the build folder. Without paths, addresses and offsets both must be the same.
OD=${NM%nm}objdump; ins() { "$OD" -d --no-show-raw-insn "$1" | sed -nE 's/^ *[0-9a-f]+:\t//p' | sed -E 's/<[^>]*>//g; s/#0x[0-9a-f]+|#[0-9]+//g; s/\b[0-9a-f]{4,}\b//g; s/, \]/]/g'; }
for f in "lib/libMB_DDF.so.$V" tests/mbddf_selftest tests/mbddf_perf; do
  ins "$T/build/out/$N/$f" > "$T/i1"; ins "$W/out-final/$N/$f" > "$T/i2"; [ "$(wc -l < "$T/i1")" -gt 1000 ]; cmp "$T/i1" "$T/i2"
  echo "clean build: $f: the same $(wc -l < "$T/i1") instructions as in the bundle (addresses and constants not compared)"; done
(cd "$T/build/out/$N" && find . -type f | sort) > "$T/f1"; (cd "$W/out-final/$N" && find . -type f | sort) > "$T/f2"; cmp "$T/f1" "$T/f2"
(cd "$T/build/out/$N" && find . -type f ! -name 'libMB_DDF.so.*' ! -name 'mbddf_*' -exec sha256sum {} + | sort) > "$T/h1"
(cd "$W/out-final/$N" && find . -type f ! -name 'libMB_DDF.so.*' ! -name 'mbddf_*' -exec sha256sum {} + | sort) > "$T/h2"; cmp "$T/h1" "$T/h2"; echo "clean build: same files as the bundle"
# ---- the other files
cp "$W/out-final/$N.tar.gz" "$W/out-final/libMB_DDF.so.$V.debug" "$W/doc/MB_DDF-$V-UserGuide.docx" "$D/"
chmod 644 "$D"/*.gz "$D"/*.patch "$D"/*.docx

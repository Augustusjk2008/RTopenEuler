#!/bin/bash
# wine-prep.sh PKG_DIR FULL_ZIP: drive D: for wine-run.sh: the sysroot package in D:\tc, a project of the base template in D:\work\base
# and the full template in D:\work\proj. The option files are those that setup.ps1 wrote for sp/install (sp/pkgtest.sh), with D: paths.
set -e; cd "$(dirname "$0")"; W=$PWD/wine/d; PKG=$(realpath "$1"); FULL=$(realpath "$2"); I=$(realpath ../sp/install/rk1-sysroot); ARM=$(ls -d "$PWD"/../../arm-gnu-11.3/linux/*/bin)
rm -rf "$W/tc/rk1-sysroot" "$W/work"; mkdir -p "$W/tc" "$W/work"; python3 -I -m zipfile -e "$PKG/rk1-sysroot-oe2203sp3-k5.10.zip" "$W/tc"
cmp "$I/manifest.json" "$W/tc/rk1-sysroot/manifest.json"   # sp/install must be the same package
for k in c cxx; do sed "s|$I|D:/tc/rk1-sysroot|g" "$I/rk1-$k.rsp" > "$W/tc/rk1-sysroot/rk1-$k.rsp"; ! grep -q "$HOME" "$W/tc/rk1-sysroot/rk1-$k.rsp"; done
bash ../sp/make-proj.sh "$PKG/rk1-app-template.zip" "$W/work/base" D:/work/base/extra/inc "$ARM" "$I"
T=$(mktemp -d); python3 -I -m zipfile -e "$FULL" "$T"; mv "$T/rk1-app-template-full" "$W/work/proj"; rmdir "$T"; ls "$W/work"

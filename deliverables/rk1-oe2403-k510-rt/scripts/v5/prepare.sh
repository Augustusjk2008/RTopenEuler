#!/usr/bin/env bash
# Build from the independently verified V4 downloads, without modifying the seed.
source "$(dirname "$0")/env.sh"
check_sources
mkdir -p "$work"
exec 9>"$work/build.lock"
flock -n 9 || fail 'V5 build in progress'
[[ ! -e "$build" ]] || fail 'Use a new work directory or resume with build.sh'
"$scripts/sources.sh"
mkdir -p "$build"/{conf,sstate-cache,v4-sources} "$work/logs"
cp -a "$seed/downloads" "$build/"
lock4=$board/yocto/sources-v4.lock
lock5=$board/yocto/sources-v5.lock
socket=$build/downloads/git2/git.pengutronix.de.git.tools.libsocketcan.git
rev=$(awk '$1=="source" && $2=="libsocketcan" {print $3}' "$lock4")
tree=$(awk '$1=="tree" && $2=="libsocketcan" {print $3}' "$lock4")
test "$(git -C "$socket" rev-parse "$rev^{tree}")" = "$tree"
test ! -s "$socket/objects/info/alternates"
while read -r kind name digest path; do
    [[ $kind == sha256 && $path == https://* ]] || continue
    dest=$build/v4-sources/$name
    if [[ $name == libgpiod-* ]]; then dest=$build/downloads/$name
    else install -m644 "$seed/v4-sources/$name" "$dest"; fi
    printf '%s  %s\n' "$digest" "$dest" | sha256sum -c -
done < "$lock4"
bench=$(awk '$1=="rtbench" {print $3}' "$lock5")
for file in rtbench.cpp rtbench_abi.h kmod/Makefile kmod/rk1_rtbench.c; do
    git -C "$repo" show "$bench:tools/rk1-rtbench/board/$file" >"$build/v4-sources/${file##*/}"
done
# Keep the agreed private initial credential and mandatory password change.
hash=${RK1_HASH_FILE:-"$seed/conf/rk1-initial.hash"}
[[ -f $hash && ! -L $hash && $(stat -c %a "$hash") == 600 ]] || fail 'Expected a private SHA512-crypt hash'
install -m600 "$hash" "$build/conf/rk1-initial.hash"
cp "$board/yocto/conf/bblayers.conf.in" "$build/conf/bblayers.conf"
cp "$board/yocto/conf/rk1-stage.inc" "$build/conf/"
cat > "$build/conf/access.inc" <<'CONF'
BB_NO_NETWORK = "1"
OPENEULER_FETCH = "disable"
SSTATE_MIRRORS:prepend = "file://.* file:///home/openeuler/seed/PATH \n "
SSTATE_MIRRORS:prepend = "file://.* file:///home/openeuler/seed-v2/PATH \n "
SSTATE_MIRRORS:prepend = "file://.* file:///home/openeuler/seed-v3/PATH \n "
SSTATE_MIRRORS:prepend = "file://.* file:///home/openeuler/seed-v4/PATH \n "
CONF
sed -e '/^require conf\/ssh-stage.inc$/d' -e 's/PARALLEL_MAKE = "-j 6"/PARALLEL_MAKE = "-j 4"/' \
    -e 's/BB_NUMBER_THREADS = "4"/BB_NUMBER_THREADS = "3"/' \
    "$board/yocto/conf/local.conf.in" >"$build/conf/local.conf"
printf '\nrequire conf/rk1-v5.inc\nPARALLEL_MAKE:pn-linux-openeuler-rt = "-j 8"\n' >> "$build/conf/local.conf"
touch "$build/conf/rk1-v5.ready"
echo "Prepared V5 in $build"

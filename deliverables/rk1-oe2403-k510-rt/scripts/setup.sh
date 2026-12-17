#!/usr/bin/env bash
# Prepare the pinned layers and render the two BitBake templates.
source "$(dirname "$0")/common.sh"
mode=${1:-offline}
[[ $mode == offline || $mode == online ]] || fail "Usage: setup.sh [offline|online]"
[[ ! -e "$build/conf" ]] || fail "Existing conf preserved. Reuse build.sh or choose another RK1_WORK."
mkdir -p "$work" "$build"
if [[ $mode == online ]]; then
    [[ $src == "$work/src" && ! -e $src ]] || fail "Online setup needs a fresh RK1_WORK/src"
    mkdir "$src"
    docker pull "$container"
    while read -r type name rev url; do
        [[ $type == layer ]] || continue
        git init -q "$src/$name"
        git -C "$src/$name" remote add upstream "$url"
        git -C "$src/$name" fetch --depth=1 --no-tags upstream "$rev"
        git -C "$src/$name" checkout --detach FETCH_HEAD
    done < "$lock"
fi
docker image inspect "$container" >/dev/null
check_sources
cfg=$(mktemp -d "$build/prepare.XXXXXXXX")
chmod 755 "$cfg"
for f in local.conf bblayers.conf; do
    cp "$board/yocto/conf/$f.in" "$cfg/$f"
done
cp "$board/yocto/conf/"{rk1-stage,ssh-stage}.inc "$cfg/"
if [[ $mode == offline ]]; then
    printf 'BB_NO_NETWORK = "1"\nOPENEULER_FETCH = "disable"\n' >"$cfg/access.inc"
else
    printf 'BB_NO_NETWORK = "0"\n' >"$cfg/access.inc"
fi
printf '%s\n' "$src" > "$cfg/source.path"
printf '%s\n' "$mode" > "$cfg/access.mode"
mv -T "$cfg" "$build/conf"
echo "Configured $build ($mode)"

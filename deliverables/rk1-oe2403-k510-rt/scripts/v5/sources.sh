#!/usr/bin/env bash
# This is the only stage that needs network access when the extra pins are absent.
source "$(dirname "$0")/env.sh"
export GIT_TERMINAL_PROMPT=0
mkdir -p "$work/src"
while read -r kind name rev url; do
    [[ $kind == source ]] || continue
    dir="$work/src/$name"
    if [[ ! -d "$dir/.git" ]]; then
        stage=$(mktemp -d "$work/fetch-$name.XXXXXXXX")
        git -C "$stage" init -q
        git -C "$stage" fetch --no-tags --depth=1 "$url" "$rev"
        git -C "$stage" checkout -q --detach "$rev"
        mv -T "$stage" "$dir"
    fi
    test "$(git -C "$dir" rev-parse HEAD)" = "$rev"
    test -z "$(git -C "$dir" status --porcelain --ignored)"
    echo "OK $name $rev"
done < "$board/yocto/sources-v5.lock"

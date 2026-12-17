# Shared paths for RK1 V3. Source this from a Bash entry point.
set -euo pipefail
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
board=$(dirname "$here")
work=$(realpath -m "${RK1_WORK:?Set RK1_WORK to an external Linux work directory}")
src=$(realpath -m "${RK1_SRC:-$work/src}")
build=$work/build/rk1-v3
deploy=$build/tmp/deploy/images/rk3588-fc
target=$build/tmp/work/rk3588_fc-openeuler-linux
native=$target/openeuler-image/1.0-r0/recipe-sysroot-native/usr/bin
lock=$board/yocto/sources.lock
container=$(awk '$1=="container" {print $2}' "$lock")
fail() { echo "$*" >&2; exit 1; }
for dir in "$work" "$src"; do
    case "$dir/" in /|"$board/"*|*","*|*" "*) fail "Choose external paths without spaces or commas" ;; esac
done
check_sources() {
    local type name rev url
    while read -r type name rev url; do
        case "$type" in
            layer|source)
                if [[ $type == source && ! -d "$src/$name/.git" && $mode == online ]]; then continue; fi
                [[ $(git -C "$src/$name" rev-parse HEAD) == "$rev" ]] || fail "Check $name at $rev"
                ;;
            manifest-sha256)
                printf '%s  %s\n' "$name" "$src/yocto-meta-openeuler/.oebuild/manifest.yaml" | sha256sum -c -
                ;;
        esac
    done < "$lock"
}

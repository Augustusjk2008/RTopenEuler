#!/bin/bash
# Installs the RK1 health service from this folder. Run it as root, on the board.
#   ./install.sh              installs or upgrades the service and starts it
#   ./install.sh --root DIR   only copies the files below DIR; for building images
set -Eeuo pipefail
umask 022
cd -- "$(dirname -- "$0")"
root=
case "$#:${1:-}" in
0:) ;;
2:--root) root=$(cd -- "$2" && pwd -P); root=${root%/} ;;
*) sed -n '2,4s/^# \{0,1\}//p' "$0" >&2; exit 2 ;;
esac
[[ $EUID -eq 0 ]] || { echo "install.sh: run it as root" >&2; exit 1; }
sha256sum --quiet -c SHA256SUMS

config=etc/rk1/uav-health.conf
while IFS= read -r path; do
    target=$root/$path
    # The image has no cmp or diff.
    if [[ $path == "$config" && -e $target && $(sha256sum < "$path") != "$(sha256sum < "$target")" ]]; then
        echo "keeping the settings in $target; the new defaults are in $target.new"
        target=$target.new
    fi
    mkdir -p "$(dirname "$target")"
    # A new file takes the place of the old one: programs that are running keep the one they have.
    cp -d --preserve=mode "$path" "$target.installing"
    chown -h root:root "$target.installing"
    mv -f "$target.installing" "$target"
done < <(find usr etc ! -type d | sort)
[[ -z $root ]] || exit 0

units="rk1-uav-health.socket rk1-uav-health.service"
ldconfig
# shellcheck disable=SC2086
{
    systemctl stop $units 2>/dev/null || true   # an upgrade; running applications register with the new service
    systemctl daemon-reload
    systemctl enable $units
    systemctl start $units
}
rk1-healthctl || [[ $? -le 2 ]] || { echo "install.sh: the service does not answer; see: journalctl -u rk1-uav-health" >&2; exit 1; }

#!/bin/bash
# Stops the RK1 health service and removes what install.sh has installed. Run it as root, on the board.
# Applications that use the library do not start any more without it.
#   ./uninstall.sh            keeps /etc/rk1/uav-health.conf
#   ./uninstall.sh --purge    removes it as well
set -Eeuo pipefail
cd -- "$(dirname -- "$0")"
case "$#:${1:-}" in
0: | 1:--purge) ;;
*) sed -n '2,5s/^# \{0,1\}//p' "$0" >&2; exit 2 ;;
esac
[[ $EUID -eq 0 ]] || { echo "uninstall.sh: run it as root" >&2; exit 1; }

systemctl disable --now rk1-uav-health.socket rk1-uav-health.service || true
config=etc/rk1/uav-health.conf
while IFS= read -r path; do
    [[ $path == "$config" && ${1:-} != --purge ]] || rm -f "/$path"
done < <(find usr etc ! -type d)
[[ ${1:-} != --purge ]] || rm -f "/$config.new"
rmdir --ignore-fail-on-non-empty /usr/local/include/rk1 /usr/local/lib64/cmake/RK1UAVHealth /usr/local/lib64/cmake /etc/rk1 2>/dev/null || true
systemctl daemon-reload
systemctl reset-failed rk1-uav-health.socket rk1-uav-health.service 2>/dev/null || true
ldconfig
echo "the RK1 health service has been removed"

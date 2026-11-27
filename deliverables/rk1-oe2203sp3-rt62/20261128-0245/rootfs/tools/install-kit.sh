#!/bin/bash
set -Eeuo pipefail
cd "$(dirname "$0")"
declare -a rpms=()
while IFS=$'\t' read -r name hash bytes url; do
    [[ $name != NEVRA ]] || continue
    file="rpms/${url##*/}"
    echo "$hash  $file" | sha256sum -c -
    signature=$(rpmkeys -Kv "$file")
    grep -E 'Signature, key ID [[:xdigit:]]+: OK' <<< "$signature"
    rpms+=("$PWD/$file")
done < packages.lock.tsv
dnf --disablerepo='*' --setopt=localpkg_gpgcheck=1 --setopt=install_weak_deps=False install "${rpms[@]}"
if [[ -d tools ]]; then
    install -d /usr/local/bin /usr/local/share/licenses/rt-tests
    install -m 0755 tools/{cyclictest,uart-loop.py} /usr/local/bin/
    install -m 0644 tools/COPYING.rt-tests /usr/local/share/licenses/rt-tests/COPYING
fi

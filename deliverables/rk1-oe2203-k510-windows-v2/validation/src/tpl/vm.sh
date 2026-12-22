#!/bin/bash
# vm.sh run CMD... | vm.sh put FILE... DEST | vm.sh get SRC DEST   (the VM started by vmd.py)
D=$REPO/tmp/mbddf-1.2.0/${VM:-vm}
P=$(python3 -c "import json;print(json.load(open('$D/vm.json'))['port'])")
O=(-i "$D/home/.ssh/id_ed25519" -o UserKnownHostsFile="$D/home/.ssh/known_hosts" -o StrictHostKeyChecking=accept-new -o IdentitiesOnly=yes -o LogLevel=ERROR)
case $1 in
run) shift; ssh "${O[@]}" -p "$P" root@127.0.0.1 "$*" ;;
tty) shift; ssh -tt "${O[@]}" -p "$P" root@127.0.0.1 "$*" ;;
put) shift; dest=${!#}; set -- "${@:1:$#-1}"; for f in "$@"; do printf 'put "%s" "%s"\n' "$f" "$dest"; done | sftp -q -b - "${O[@]}" -P "$P" root@127.0.0.1 >/dev/null ;;
get) printf 'get "%s" "%s"\n' "$2" "$3" | sftp -q -b - "${O[@]}" -P "$P" root@127.0.0.1 >/dev/null ;;
esac

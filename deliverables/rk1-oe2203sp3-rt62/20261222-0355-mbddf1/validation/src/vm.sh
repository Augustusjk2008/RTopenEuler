#!/bin/bash
# vm.sh COMMAND: run on the test VM as root.  vm.sh -put FILES... DIR: copy to it.
D=$REPO/tmp/mbddf-1.2.0/vm
P=$(sed 's/[^0-9]//g' $D/vm.json)
O="-i $D/home/.ssh/id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR"
if [ "$1" = -put ]; then shift; exec scp -q -r $O -P $P "${@:1:$#-1}" root@127.0.0.1:"${@: -1}"; fi
exec ssh $O -p $P root@127.0.0.1 "$@"

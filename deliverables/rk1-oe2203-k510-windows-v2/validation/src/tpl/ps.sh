#!/bin/bash
# ps.sh PROJECT build.ps1|debug.ps1 ARGS... : the project's scripts with PowerShell 7, Arm GNU 11.3 for Linux and the VM as the board
R=$REPO; V=$R/tmp/mbddf-1.2.0/${VM:-vm}; P=$1; s=$2; shift 2
export RK1_SYSROOT=$R/tmp/mbddf-1.2.0/sp/install/rk1-sysroot PATH=$(ls -d $R/tmp/arm-gnu-11.3/linux/*/bin):$R/tmp/winsdk-inputs/cmake-only:$R/tmp/winsdk-inputs/ninja/linux:/usr/bin:/bin:/usr/sbin
if [ -f $V/vm.json ]; then
  export HOME=$V/home RK1_BOARD=127.0.0.1 SSH_ASKPASS=$V/askpass.sh SSH_ASKPASS_REQUIRE=force
  export RK1_SSH_OPTIONS="-i $V/home/.ssh/id_ed25519 -o UserKnownHostsFile=$V/home/.ssh/known_hosts -o IdentitiesOnly=yes -o Port=$(python3 -c "import json;print(json.load(open('$V/vm.json'))['port'])")"
fi
unset DISPLAY; cd $P && exec $R/tmp/winsdk-inputs/pwsh/bin/pwsh -NoProfile -File ./$s "$@"

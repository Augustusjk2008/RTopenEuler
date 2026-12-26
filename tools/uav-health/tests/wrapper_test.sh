#!/usr/bin/env bash
# Tests windows/rk1-healthctl.ps1 with PowerShell 7 on this PC and a stand-in for ssh that shows its arguments.
#   wrapper_test.sh PWSH [FOLDER]
# FOLDER: where rk1-healthctl.ps1 is, for example tools/ of the unpacked Windows package; default: windows/ of this tree.
set -Eeuo pipefail
[[ $# -ge 1 && $# -le 2 && -x $1 ]] || { sed -n '2,4s/^# \{0,1\}//p' "$0" >&2; exit 2; }
PWSH=$(realpath "$1")
SCRIPT=$(realpath "${2:-$(dirname "$0")/../windows}")/rk1-healthctl.ps1
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
mkdir "$OUT/bin" "$OUT/empty"
printf '#!/bin/sh\nprintf "[%%s]" "$@"; echo\nexit "${FAKE_EXIT:-0}"\n' > "$OUT/bin/ssh"
chmod +x "$OUT/bin/ssh"
failed=0

# check NAME EXIT TEXT [VAR=VALUE...] -- [OPTION...]: the script ends with EXIT and prints TEXT
check() {
    local name=$1 want=$2 text=$3 got=0 printed
    shift 3
    local -a variables=()
    while [[ $1 != -- ]]; do variables+=("$1"); shift; done
    shift
    printed=$(env -u RK1_SSH_OPTIONS PATH="$OUT/bin:/usr/bin:/bin" "${variables[@]}" "$PWSH" -NoProfile -File "$SCRIPT" "$@" 2>&1) || got=$?
    if [[ $got == "$want" && $printed == *"$text"* ]]; then
        echo "$name: ok"
    else
        echo "$name: FAILED, exit $got instead of $want, printed: $printed"
        failed=1
    fi
}

options='[-o][StrictHostKeyChecking=accept-new][-o][ConnectTimeout=10]'
check "default address"     0 "$options[root@192.168.137.100][rk1-healthctl status]" --
check "fault, JSON, host"   2 "$options[test@10.0.0.5][rk1-healthctl status --json]" FAKE_EXIT=2 -- -Json -RemoteHost 10.0.0.5 -RemoteUser test
check "warning"             1 "[rk1-healthctl status]" FAKE_EXIT=1 --
check "service is off"      3 "[rk1-healthctl status]" FAKE_EXIT=3 --
check "ssh options"         255 "$options[-p][2222][root@192.168.137.100][rk1-healthctl status]" "RK1_SSH_OPTIONS= -p 2222 " FAKE_EXIT=255 --
check "not on the board"    127 "找不到 rk1-healthctl" FAKE_EXIT=127 --
check "no ssh on the PC"    255 "找不到 ssh" "PATH=$OUT/empty" --
check "unknown option"      1 "" -- -Unknown
exit $failed

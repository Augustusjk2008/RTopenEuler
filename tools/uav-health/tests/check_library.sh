#!/usr/bin/env bash
# What can be seen in the client library itself. usage: check_library.sh LIBRARY [TOOL-PREFIX]
set -Eeuo pipefail
library=$1 prefix=${2:-}
fail() { echo "check_library.sh: $library: $*" >&2; exit 1; }

real_time="heartbeat set_fault_bits set_progress set_state"
expected=$(printf 'rk1_health_%s\n' client_close client_open client_options_init client_status query $real_time | sort)
exported=$("${prefix}nm" -D --defined-only "$library" | awk '{print $NF}' | sort)
[[ $exported == "$expected" ]] || fail "exports other names than the functions of rk1/uav_health.h:"$'\n'"$exported"

dynamic=$("${prefix}readelf" -d "$library")
grep -q 'SONAME.*\[libRK1_UAV_Health\.so\.0\.2\]' <<<"$dynamic" || fail "wrong SONAME"
needed=$(sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' <<<"$dynamic" | grep -vx -e 'libc\.so\.6' -e 'ld-linux-aarch64\.so\.1' || true)
[[ -z $needed ]] || fail "needs $needed: C programs must be able to use it without the C++ library"
! grep -qE 'RPATH|RUNPATH' <<<"$dynamic" || fail "has a run path"

# The real-time calls do not call anything and make no system call. The helper of the compiler is allowed: it chooses
# between the two ways to add atomically, depending on the CPU.
for name in $real_time; do
    code=$("${prefix}objdump" -d --no-show-raw-insn --disassemble="rk1_health_$name" "$library" | grep -E '^ +[0-9a-f]+:' || true)
    [[ -n $code ]] || fail "rk1_health_$name cannot be found"
    others=$(grep -oE '<[^>+]+' <<<"$code" | tr -d '<' | sort -u | grep -vx -e "rk1_health_$name" -e '__aarch64_ldadd8_relax' || true)
    [[ -z $others ]] || fail "rk1_health_$name uses $others"
    ! grep -qE '\s(call|syscall|sysenter|int|blr|br|svc)\s*' <<<"$code" || fail "rk1_health_$name calls something:"$'\n'"$code"
done
echo "library: ok (9 functions, needs only the C library, real-time calls without calls)"

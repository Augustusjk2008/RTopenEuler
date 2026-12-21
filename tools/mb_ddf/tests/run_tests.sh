#!/bin/bash
# MB_DDF board test suite: functional checks, then performance measurements.
#   ./run_tests.sh              full run (about 1 minute on the RK1)
#   ./run_tests.sh --quick      shorter performance runs
#   ./run_tests.sh --func       functional checks only
#   ./run_tests.sh --perf       performance measurements only
#   ./run_tests.sh --installed  test the library installed by install.sh instead of ../lib
# Other options go to mbddf_perf, for example --cpus 4,5,6,7, --no-rt, --crc table (original lookup-table
# checksum) or --deep-sleep-pass never (skip the second run with deep sleep blocked).
# The tests use private shared-memory segments (/dev/shm/MB_DDF_SELFTEST_*) and remove them at the
# end, so applications using MB_DDF can keep running. Run as root for real-time priorities and for
# the second performance run with deep sleep blocked.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
quick=
func=1
perf=1
perf_args=()
for a in "$@"; do
    case "$a" in
        --quick) quick=--quick ;;
        --func) perf= ;;
        --perf) func= ;;
        --installed) export LD_LIBRARY_PATH=${MBDDF_INSTALLED_LIBDIR:-/usr/local/lib64} ;;
        -h | --help) sed -n 2,13p "$0"; exit 0 ;;
        *) perf_args+=("$a") ;;
    esac
done

log=${MBDDF_TEST_LOG:-$PWD/mbddf-test-$(date +%Y%m%d-%H%M%S).log}
work=$(mktemp -d /tmp/mbddf-test.XXXXXX) || exit 1
seg_f=/MB_DDF_SELFTEST_$$_F
seg_p=/MB_DDF_SELFTEST_$$_P

remove_segment() {  # the segment, its semaphore and its init lock file
    rm -f "/dev/shm$1" "/dev/shm/sem.${1#/}_sem" "/tmp/_${1#/}.init.lock"
}
cleanup() {
    remove_segment "$seg_f"
    remove_segment "$seg_p"
    rm -rf "$work"
}
trap cleanup EXIT
trap 'exit 130' INT TERM

# Segments left behind by an earlier run that was killed.
for f in /dev/shm/MB_DDF_SELFTEST_*; do
    [ -e "$f" ] || continue
    name=${f#/dev/shm/}
    pid=${name#MB_DDF_SELFTEST_}
    pid=${pid%%_*}
    case "$pid" in *[!0-9]* | '') continue ;; esac
    kill -0 "$pid" 2>/dev/null || remove_segment "/${name%_sem}"
done

cat >"$work/func.ini" <<'EOF'
[dds]
shared_memory_mib = 64
default_topic_ring_kib = 256
EOF
cat >"$work/perf.ini" <<'EOF'
[dds]
shared_memory_mib = 64
default_topic_ring_kib = 4096
EOF

free_mb=$(df -Pm /dev/shm 2>/dev/null | awk 'NR == 2 {print $4}')
{
    echo "MB_DDF test suite, $(date '+%Y-%m-%d %H:%M:%S')"
    echo "  board    $(tr -d '\0' </proc/device-tree/model 2>/dev/null || hostname)"
    echo "  kernel   $(uname -r) $(uname -v)"
    echo "  CPUs     $(nproc), user $(id -un)$([ "$(id -u)" -eq 0 ] || echo ' (not root: no real-time priorities)')"
    echo "  /dev/shm ${free_mb:-?} MiB free (the tests need at least 140 MiB)"
} | tee "$log"
if [ -n "${free_mb:-}" ] && [ "$free_mb" -lt 140 ]; then
    echo "not enough space in /dev/shm" | tee -a "$log"
    exit 1
fi

fstatus=skipped
pstatus=skipped
if [ -n "$func" ]; then
    echo | tee -a "$log"
    MB_DDF_SHM_NAME=$seg_f "$HERE/mbddf_selftest" --config "$work/func.ini" --example "$HERE/../etc/dds.ini.example" 2>&1 | tee -a "$log"
    [ "${PIPESTATUS[0]}" -eq 0 ] && fstatus=PASS || fstatus=FAIL
    remove_segment "$seg_f"
fi
if [ -n "$perf" ]; then
    echo | tee -a "$log"
    MB_DDF_SHM_NAME=$seg_p "$HERE/mbddf_perf" --config "$work/perf.ini" $quick ${perf_args[@]+"${perf_args[@]}"} 2>&1 | tee -a "$log"
    [ "${PIPESTATUS[0]}" -eq 0 ] && pstatus=PASS || pstatus=FAIL
    remove_segment "$seg_p"
fi
echo | tee -a "$log"
echo "SUMMARY functional: $fstatus, performance: $pstatus   (log: $log)" | tee -a "$log"
[ "$fstatus" != FAIL ] && [ "$pstatus" != FAIL ]

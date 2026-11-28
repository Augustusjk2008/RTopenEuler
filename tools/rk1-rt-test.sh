#!/usr/bin/env bash
# Entry point for the offline board kit. Installation and measurement are separate commands.
set -euo pipefail
kit=$(cd -- "$(dirname -- "$0")" && pwd -P)
export LC_ALL=C
export PATH="/usr/local/bin:$PATH"

usage() {
    echo "用法: bash rk1-rt-test.sh install | quick | idle <win1|linux|镜像SHA256> | loaded <win1|linux|镜像SHA256>" >&2
    exit 2
}

mode=${1:-}
case "$mode" in
    install)
        [[ $# == 1 ]] || usage
        [[ $EUID == 0 ]] || { echo '安装请在板上以 root 运行。' >&2; exit 1; }
        cd "$kit"
        sha256sum --quiet -c CONTENTS.sha256
        bash bench/install.sh
        echo '安装完成。可运行 bash rk1-rt-test.sh quick 试跑 30 秒。'
        exit 0 ;;
    quick)
        [[ $# == 1 ]] || usage
        seconds=30 ;;
    idle|loaded)
        [[ $# == 2 ]] || usage
        case "$2" in
            win1|linux)
                digest=$(awk -v key="$2" '$1 == key { print $2 }' "$kit/image-ids.tsv")
                # Check the Linux payload common to both published flashing formats.
                (cd /boot && sha256sum --quiet -c "$kit/boot-files.sha256") ;;
            *) digest=$2 ;;
        esac
        [[ $digest =~ ^[0-9a-f]{64}$ ]] || usage
        seconds=1800
        if [[ $mode == loaded ]]; then seconds=7200; fi ;;
    *) usage ;;
esac

command -v cyclictest >/dev/null || { echo '找不到 cyclictest，请先运行 install。' >&2; exit 1; }
base=${RK1_RT_RESULTS:-/var/tmp/rk1-rt-results}
mkdir -p -- "$base"
run=$(mktemp -d -- "$(realpath "$base")/$mode-XXXXXXXX")
out="$run/data"
cpus=$(cat /sys/devices/system/cpu/online)
echo "结果目录 $run"
{
    date -Ins
    uname -a
    echo "mode=$mode requested_seconds=$seconds online_cpus=$cpus"
    sha256sum "$(command -v cyclictest)"
    if [[ -r /sys/kernel/realtime ]]; then echo "realtime=$(cat /sys/kernel/realtime)"; fi
    if [[ -r /sys/devices/system/cpu/isolated ]]; then echo "isolated_cpus=$(cat /sys/devices/system/cpu/isolated)"; fi
    grep '^Cpus_allowed_list:' /proc/self/status
    cat /proc/cmdline
} >"$run/context.txt"
read -r start _ </proc/uptime
if [[ $mode == quick ]]; then
    mkdir "$out"
    args=(--policy=fifo --priority=80 --interval=1000 --mlockall "--affinity=$cpus" --threads
          "--duration=$seconds" --default-system --quiet --histogram=10000
          "--histfile=$out/histogram.txt" "--json=$out/cyclictest.json")
    printf '%q ' cyclictest "${args[@]}" >"$out/command.txt"
    printf '\n' >>"$out/command.txt"
    if ! cyclictest "${args[@]}" >"$out/cyclictest.stdout" 2>"$out/cyclictest.stderr"; then
        cat "$out/cyclictest.stderr" >&2
        exit 1
    fi
else
    echo "image_source=$2 verified_sha256=$digest" >>"$run/context.txt"
    if ! bash "$kit/collect.sh" "$mode" "$digest" "$out"; then
        if [[ -s $out/cyclictest.stderr ]]; then cat "$out/cyclictest.stderr" >&2; fi
        echo "采集未完成。请核对 RK1 板型、实时内核、/boot 挂载和 $run 中的日志。" >&2
        exit 1
    fi
fi
read -r end _ </proc/uptime
elapsed=$((10#${end%.*} - 10#${start%.*}))
echo "elapsed_seconds=$elapsed" >>"$run/context.txt"
if (( elapsed + 1 < seconds )); then
    echo "提前结束，已保存原始输出。要求至少运行 $seconds 秒。" >&2
    exit 1
fi
if grep -Fq 'Could not set CPU affinity' "$out/cyclictest.stderr"; then
    echo "测量线程未能按要求绑核，详见 $out/cyclictest.stderr。" >&2
    exit 1
fi
python3 "$kit/latency-summary.py" "$out/cyclictest.json" >"$run/summary.tmp"
mv -- "$run/summary.tmp" "$run/summary.json"
python3 - "$run/summary.json" "$cpus" <<'PY'
import json, sys
with open(sys.argv[1]) as f:
    result = json.load(f)
expected = set()
for item in sys.argv[2].split(","):
    first, _, last = item.partition("-")
    expected.update(range(int(first), int(last or first) + 1))
observed = {int(cpu) for cpu in result["cpu"]}
if observed != expected:
    sys.exit(f"CPU coverage differs: requested {sorted(expected)}, reported {sorted(observed)}")
all_cpus = result["all"]
print("Samples={samples}  P99={p99_us} us  P99.9={p99_9_us} us  Max={max_us} us  "
      "Overflow={overflow_samples}".format(**all_cpus))
PY
echo "每核数据和原始记录已保存到 $run"

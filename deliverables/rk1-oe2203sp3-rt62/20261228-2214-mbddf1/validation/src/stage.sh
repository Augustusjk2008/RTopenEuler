#!/bin/bash
# stage.sh: fill validation/ of the deliverable: the steps of board.sh (one file each), build-checks.txt, host-checks.txt (hostsum.py), src/
set -euo pipefail
R=$REPO; W=$R/tmp/mbddf-1.2.2; Q=$R/tmp/rel122/vmq; D=$R/deliverables/rk1-oe2203sp3-rt62/20261228-2214-mbddf1; V=$D/validation
[ ! -e "$V" ] || { echo "$V exists"; exit 1; }
mkdir -p "$V/src"; cd "$W"
# ---- the steps on the board image, from several VMs (qemu-run.txt)
split() { sed 's/\x1b\[[0-9;]*m//g' "$1" | awk -v v="$V" -v keep=" $2 " -v x="${3:-}" '/^##### [0-9][0-9]-/ {f = index(keep, " " substr($2, 1, 2) " ") ? v "/" $2 x ".txt" : ""; next} /^##### end/ {f = ""} f {print > f}'; }
split $Q/mbddf-first.txt "00 01 02 03 04 05 06 07 09"; split $Q/mbddf-first.txt "08" -first-run; split $Q/mbddf-rest.txt "11 12 13 14 16"; split $Q/mbddf-10.txt "10 15"
sed 's/\x1b\[[0-9;]*m//g' $Q/pub.txt | awk -v v="$V" '/^##### /{f = ($2 ~ /^08/) ? v "/08-publish-time-repeated.txt" : ""; next} f {print >> f}'
sed 's/\x1b\[[0-9;]*m//g' $Q/stress-check.txt > "$V/stress-test-check.txt"
sed 's/\x1b\[[0-9;]*m//g' $Q/pub-check.txt > "$V/08-publish-time-100ms.txt"
{ echo "board.sh in QEMU with the image 20261228-2214 (8 CPUs, cortex-a76, 3 GiB), as root, in several VMs; the files NN-*.txt are its steps."
  echo
  echo "1. all steps: steps 00-07 and 09, and 08-publish-time-first-run.txt. Step 10 did not end: board.sh started the programs that it then kills"
  echo "   through its shell function new() in the background, so \$! was a subshell. kill ended the subshell, the programs went on waiting and kept"
  echo "   the output pipe of the step open. board.sh now starts them directly."
  echo "2. steps 00 10-16: steps 11-14 and 16. Step 10 ended after less than a second with \"STUCK killed 1 waiters and 0 publishers\": stress.cpp"
  echo "   compared the time of the survivors' last message with the clock, and that time started at 0. A survivor that had not yet sent or read"
  echo "   its first message at the first check therefore counted as stuck for more than 2 s. stress.cpp now starts with the current time."
  echo "   stress-test-check.txt: the old and the corrected test program, started many times with the libraries 1.2.0 and 1.2.2."
  echo "3. steps 00 10 15 with the corrected test program: step 10 and the kernel log. $(tail -1 $Q/mbddf-10.log)"
  echo "4. steps 00 08, twice: 08-publish-time-repeated.txt. $(tail -1 $Q/pub.log)"
  echo "   Another application kept most of the PC busy in the runs 1 and 4, and the virtual CPUs stood still for up to about 10 ms at a time."
  echo "   The waits that this step provokes are 5 ms long, so it cannot tell the two versions apart here."
  echo "5. the same with a competing task that keeps the core busy for 100 ms at a time: 08-publish-time-100ms.txt. $(tail -1 $Q/pub-check.log)"
  echo; echo "Kernel log of the runs 2 to 5 (BUG, WARNING, Oops, hung task, RCU stall): $(cat $Q/mbddf-rest.dmesg $Q/stress-check.dmesg $Q/mbddf-10.dmesg $Q/pub.dmesg $Q/pub-check.dmesg | grep -ciE 'BUG:|WARNING: |Oops|hung task|rcu.*stall' || true) lines; serial console of run 1: $(grep -aciE 'BUG:|WARNING: |Oops|hung task|rcu.*stall' $Q/mbddf-first.serial || true)"
} > "$V/qemu-run.txt"
# ---- build
rm -rf sym; mkdir -p sym/a sym/b; tar -xzf $R/deliverables/rk1-oe2203sp3-rt62/20261222-0355-mbddf1/mb_ddf-1.2.0-rk1-aarch64.tar.gz -C sym/a; tar -xzf "$D/mb_ddf-1.2.2-rk1-aarch64.tar.gz" -C sym/b
RE=$(ls $R/openeuler-sbc-sig/scripts/build/openeuler_gcc_arm64le/bin/*-readelf); NM=${RE%readelf}nm OD=${RE%readelf}objdump
for x in a b; do $NM -DC --defined-only sym/$x/*/lib/libMB_DDF.so.1.2.? | sed 's/^[0-9a-f]* //' | sort -u > sym/$x.txt; $NM -D --defined-only sym/$x/*/lib/libMB_DDF.so.1.2.? | awk '{print $NF}' | sort -u > sym/$x.raw; done
$NM -D --undefined-only sym/a/*/tests/mbddf_selftest sym/a/*/tests/mbddf_perf | awk 'NF {print $NF}' | grep MB_DDF | sort -u > sym/need.txt
{ echo "Build (build-rk1.sh, SDK rk1-sdk-20261128-0245 sdk2):"; grep '^checked' make-deliv.log | sort -u
  L=$(ls sym/b/*/lib/libMB_DDF.so.1.2.2)
  $RE -lW $L | grep -q GNU_RELRO; $RE -dW $L | grep -q 'FLAGS_1.*NOW'; ! $RE -dW $L | grep -q TEXTREL; $RE -lW $L | grep GNU_STACK | grep -q ' RW '; echo "hardening: full RELRO (GNU_RELRO, BIND_NOW), stack not executable, no text relocations"
  echo; echo "CRC32 instructions in libMB_DDF.so.1.2.2 (objdump):"; $OD -d $L | grep -oE '\bcrc32[bhwx]\b' | sort | uniq -c
  n=$(grep -c 'warning:' deliv/build.log); echo; echo "Compiler warnings: $n, all \"may be used uninitialized\" or \"is used uninitialized\" from GCC 12 inside std::function of libstdc++ 10 (bits/move.h), reached from $(grep -hoE 'from [^ ]*MB_DDF/[^ :]*\.cpp' deliv/build.log | sed 's/.*MB_DDF-1.2.2\///; s/^from //' | sort -u | paste -sd, | sed 's/,/, /g'); the same number as for 1.2.0 and 1.2.1."
  [ "$(grep 'warning:' deliv/build.log | grep -vcE 'bits/move.h:[0-9]+:[0-9]+: warning: .*\[-W(maybe-)?uninitialized\]$' || true)" = 0 ]
  echo; echo "Source archive, patches and a clean build (src/make-deliv.sh):"; grep -vE '^(real|user|sys|$|checked)' make-deliv.log
  echo; echo "Exported symbols that differ from 1.2.0 (< 1.2.0, > 1.2.2), nm -DC:"; diff sym/a.txt sym/b.txt || true
  echo "Undefined MB_DDF symbols of the programs built with 1.2.0 (mbddf_selftest, mbddf_perf; $(wc -l < sym/need.txt) symbols) that 1.2.2 does not export: $(comm -23 sym/need.txt sym/b.raw | wc -l)"
} > "$V/build-checks.txt"
python3 hostsum.py "$V/host-checks.txt" > /dev/null
# ---- programs and scripts, with the repository path as $REPO
cp --parents board.sh build-arm.sh func.sh rtbox.sh hostval.sh hostsum.py make-deliv.sh stage.sh killwait.cpp poll0.cpp race.cpp race.sh run.sh r64.ini r1024.ini tsan.supp lock/lockstress.cpp lock/contend.cpp lock/pubtime.cpp lock/nopi.c stress/stress.cpp stress/exitlog.cpp stress/exitloop.sh unsub/unsub.cpp logtest/logtest.cpp "$V/src/"
cp -r logtest/fulltpl1-src "$V/src/logtest/"; cp $R/tmp/irtos-1.2.1-beta/vm/run.py "$V/src/vm-run.py"; cp bt/stress-check/check.sh "$V/src/stress/stress-check.sh"; cp bt/pub-check/check.sh "$V/src/lock/pub-check.sh"
grep -rl "$R" "$V" | xargs -r sed -i "s|$R|\$REPO|g"; ! grep -rn "$(id -un)" "$V"
(cd "$D" && sha256sum -c --quiet SHA256SUMS); ls "$V" "$V/src"; cat "$V/build-checks.txt"

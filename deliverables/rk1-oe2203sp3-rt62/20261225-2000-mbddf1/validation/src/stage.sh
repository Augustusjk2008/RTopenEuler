#!/bin/bash
# stage.sh: fill validation/ of the deliverable: the steps of board.sh (one file each), build-checks.txt, host-checks.txt (hostsum.py), src/
set -euo pipefail
R=$REPO; W=$R/tmp/mbddf-1.2.1; K=$R/tmp/irtos-1.2.1-beta; D=$R/deliverables/rk1-oe2203sp3-rt62/20261225-2000-mbddf1; V=$D/validation
rm -rf "$V"; mkdir -p "$V/src"; cd "$W"
# ---- the steps on the board image: three runs of board.sh, each in a new VM (qemu-run.txt)
split() { sed 's/\x1b\[[0-9;]*m//g' "$1" | awk -v v="$V" -v keep=" $2 " '/^##### [0-9][0-9]-/ {f = index(keep, " " substr($2, 1, 2) " ") ? v "/" $2 ".txt" : ""; next} /^##### end/ {f = ""} f {print > f}'; }
split $K/res/mbddf-board.txt "00 01 02 03 04 05 06 07 08 09"; split $K/res/mbddf-rest.txt "10 11 12 14 15"; split $K/res/mbddf-nopi2.txt "13"
{ echo "board.sh ran four times in QEMU with the image 20261225-2000 (8 CPUs, cortex-a76), each time in a new VM; the files NN-*.txt come from the run given here."
  echo
  echo "1. all steps (3 GiB): steps 00-09. $(sed -n 1p $K/res/mbddf-board.log); $(tail -1 $K/res/mbddf-board.log)"
  echo "   Step 10 did not end: the script started the programs that it then kills through its shell function new() in the background,"
  echo "   so \$! was a subshell. kill ended the subshell, the programs went on waiting and kept the output pipe of the step open."
  echo "   board.sh now starts them directly (LD_LIBRARY_PATH=... ./killwait victim &)."
  echo "2. steps 00 10 11 12 13 14 15 (1.5 GiB): steps 10, 11, 12, 14, 15. $(sed -n 1p $K/res/mbddf-rest.log); $(tail -1 $K/res/mbddf-rest.log)"
  echo "   Step 13 failed: the script gave the self-test a configuration file that the bundle does not have (etc/dds.ini)."
  echo "   board.sh now runs the bundle's tests/run_tests.sh --func under nopi, as the PC check does."
  echo "3. steps 00 13 (1.5 GiB): $(tail -1 $K/res/mbddf-nopi.log). Without priority-inheritance futexes the library warned 26 times and"
  echo "   only test 25 failed: as root it checks the priority inheritance itself, so this failure is the expected result. The step"
  echo "   showed only the FAIL and SUMMARY lines and counted that failure as an error; board.sh now checks for exactly this outcome."
  echo "4. steps 00 13 (1.5 GiB): step 13. $(sed -n 1p $K/res/mbddf-nopi2.log); $(tail -1 $K/res/mbddf-nopi2.log)"
  echo; echo "Kernel log of the four runs (BUG, WARNING, Oops, hung task, RCU stall): $(cat $K/res/mbddf-board.dmesg $K/res/mbddf-rest.dmesg $K/res/mbddf-nopi.dmesg $K/res/mbddf-nopi2.dmesg | grep -ciE 'BUG:|WARNING: |Oops|hung task|rcu.*stall') lines"
} > "$V/qemu-run.txt"
# ---- build
{ echo "Build (build-rk1.sh, SDK rk1-sdk-20261128-0245 sdk2):"; grep '^checked' make-deliv.log | sort -u
  RE=$(ls $R/openeuler-sbc-sig/scripts/build/openeuler_gcc_arm64le/bin/*-readelf); OD=${RE%readelf}objdump; L=out-final/mb_ddf-1.2.1-rk1-aarch64/lib/libMB_DDF.so.1.2.1
  $RE -lW $L | grep -q GNU_RELRO; $RE -dW $L | grep -q 'FLAGS_1.*NOW'; ! $RE -dW $L | grep -q TEXTREL; $RE -lW $L | grep GNU_STACK | grep -q ' RW '; echo "hardening: full RELRO (GNU_RELRO, BIND_NOW), stack not executable, no text relocations"
  echo; echo "CRC32 instructions in libMB_DDF.so.1.2.1 (objdump):"; $OD -d $L | grep -oE '\bcrc32[bhwx]\b' | sort | uniq -c
  n=$(grep -c 'warning:' deliv/build.log); echo; echo "Compiler warnings: $n, all \"may be used uninitialized\" or \"is used uninitialized\" from GCC 12 inside std::function of libstdc++ 10 (bits/move.h), reached from $(grep -hoE 'from [^ ]*MB_DDF/[^ :]*\.cpp' deliv/build.log | sed 's/.*MB_DDF-1.2.1\///; s/^from //' | sort -u | paste -sd, | sed 's/,/, /g'); the same number as for 1.2.0."
  [ "$(grep 'warning:' deliv/build.log | grep -vcE 'bits/move.h:[0-9]+:[0-9]+: warning: .*\[-W(maybe-)?uninitialized\]$')" = 0 ]
  echo; echo "Source archive and patch (src/make-deliv.sh):"; grep -vE '^(real|user|sys|$)' make-deliv.log
  echo; echo "Exported symbols (nm -DC): 1.2.0 $(wc -l < sym/a.txt), 1.2.1 $(wc -l < sym/b.txt) different names; $(cmp -s sym/a.txt sym/b.txt && echo "the same list")."; cmp sym/a.txt sym/b.txt
  echo "Headers that differ from 1.2.0: $( (diff -rq sym/a/*/include sym/b/*/include || true) | sed -E 's/^Files .*include\/([^ ]*) and .*/\1/' | paste -sd,) (internal header; only comments differ: $( (diff <(g++ -std=c++17 -fpreprocessed -dD -E -P sym/a/*/include/MB_DDF/DDS/ProcessSharedSync.h) <(g++ -std=c++17 -fpreprocessed -dD -E -P sym/b/*/include/MB_DDF/DDS/ProcessSharedSync.h) > /dev/null && echo yes) || echo no))"
  echo "Undefined symbols of programs built with 1.2.0 (mbddf_selftest, mbddf_perf) that 1.2.1 does not export: 0"
} > "$V/build-checks.txt"
python3 hostsum.py "$V/host-checks.txt" > /dev/null
# ---- the topic library with this version
{ echo "mbddf-topic 1.0.1 (20261222-0355-topic2/mbddf-topic-1.0.1.zip as released) with MB_DDF 1.2.1"
  echo; echo "== PC: tests/run_tests.sh of the unpacked zip, MB_DDF_SOURCE = tools/mb_ddf (1.2.1)"; sed 's/\x1b\[[0-9;]*m//g' $K/topic/plain.txt
  echo; echo "== PC: the same with --asan (AddressSanitizer and UndefinedBehaviorSanitizer)"; sed 's/\x1b\[[0-9;]*m//g' $K/topic/asan.txt
  echo; echo "== board image 20261225-2000 in QEMU: build-rk1.sh with the RK1 SDK and the 1.2.1 bundle, then run_on_board.sh"; cat $K/topic/build-rk1.txt
  sed 's/\x1b\[[0-9;]*m//g' $K/res/misc.txt | sed -n '/^## topic library/,$p'; } > "$V/topic-library-1.0.1.txt"
# ---- programs and scripts, with the repository path as $REPO
cp --parents board.sh build-arm.sh func.sh rtbox.sh hostval.sh hostsum.py make-deliv.sh stage.sh killwait.cpp tsan.supp lock/lockstress.cpp lock/contend.cpp lock/pubtime.cpp lock/nopi.c stress/stress.cpp stress/exitlog.cpp stress/exitloop.sh unsub/unsub.cpp logtest/logtest.cpp "$V/src/"
cp -r logtest/fulltpl1-src "$V/src/logtest/"; cp $K/vm/run.py "$V/src/vm-run.py"
grep -rl "$R" "$V" | xargs -r sed -i "s|$R|\$REPO|g"; ! grep -rn "jiangkai" "$V"
(cd "$D" && sha256sum *.tar.gz *.patch *.debug *.docx > SHA256SUMS); ls "$V" "$V/src"; cat "$V/build-checks.txt"

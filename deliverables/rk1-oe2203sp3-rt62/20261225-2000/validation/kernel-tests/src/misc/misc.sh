#!/bin/bash
# misc.sh: on the board image: the driver built with the module kit, and the topic library 1.0.1 with MB_DDF 1.2.1
cd "$(dirname "$0")"; bad=0; echo "## uname -v: $(uname -v)"; echo "## rk1_hello.ko built with the module-build kit"
insmod rk1_hello.ko && lsmod | grep rk1_hello && dmesg | tail -n 1 && rmmod rk1_hello && dmesg | tail -n 1 || bad=1
echo "## the drivers of the image: every module loads and unloads"; n=0; for m in $(cd /lib/modules/$(uname -r) && find . -name '*.ko*' | sed 's|.*/||; s/\.ko.*//' | sort); do modprobe $m && modprobe -r $m && n=$((n + 1)) || { echo "$m failed"; bad=1; }; done; echo "$n modules"
echo "## topic library"; export LD_LIBRARY_PATH=$PWD/lib; sh topic/run_on_board.sh || bad=1
echo "## kernel log: $(dmesg | grep -ciE 'BUG:|WARNING: |Oops|hung task|rcu.*stall|segfault') faults"; exit $bad

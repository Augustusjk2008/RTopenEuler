#!/bin/bash
# topic-vm.sh CHECKDIR: runs the cross-built self-test and examples of CHECKDIR/rk1 (topic-check.sh, step cross) in the
# 20261222-0355 board image under QEMU, with the library of the released MB_DDF bundle (CHECKDIR/bundle).
# One VM (2 CPUs, 1 GiB); the programs run one after the other, as run_on_board.sh and the examples prescribe.
set -u
ROOT=$REPO
W=$(realpath "$1"); V=$W/vm; rm -rf "$V"; mkdir -p "$V"
export PATH=/usr/sbin:$PATH
pgrep -a qemu-system && { echo "a VM is already running"; exit 1; }
"$ROOT/tmp/rk1-rtbench-venv/bin/python" "$ROOT/tmp/mbddf-topic-build/vm_small.py" "$V" > "$V/vmd.log" 2>&1 &
VMD=$!
for _ in $(seq 1 300); do
  [ -f "$V/vm.json" ] && break
  kill -0 $VMD 2>/dev/null || { echo "the VM did not start"; tail -5 "$V/vmd.log"; exit 1; }
  sleep 1
done
[ -f "$V/vm.json" ] || { echo "the VM did not start in time"; touch "$V/stop"; wait $VMD; exit 1; }
PORT=$(python3 -I -c "import json,sys; print(json.load(open(sys.argv[1]))['port'])" "$V/vm.json")
OPTS="-q -i $V/home/.ssh/id_ed25519 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o BatchMode=yes -o ConnectTimeout=30"
run() { ssh $OPTS -p "$PORT" root@127.0.0.1 "$@"; }
LIB=$W/bundle/mb_ddf-1.2.0-rk1-aarch64/lib/libMB_DDF.so.1.2.0
run 'mkdir -p /data/topic/lib'
scp $OPTS -P "$PORT" "$W"/rk1/* root@127.0.0.1:/data/topic/
scp $OPTS -P "$PORT" "$LIB" root@127.0.0.1:/data/topic/lib/
{
  echo "== board image 20261222-0355 under QEMU"
  run 'uname -r; uname -v; nproc; grep -c processor /proc/cpuinfo; free -m | sed -n 2p; cd /data/topic/lib && ln -sf libMB_DDF.so.1.2.0 libMB_DDF.so.1 && sha256sum libMB_DDF.so.1.2.0; ls /usr/local/lib64/libMB_DDF* 2>/dev/null | wc -l'
  echo "library of the released bundle: $(sha256sum < "$LIB" | cut -d' ' -f1)"
  echo "== run_on_board.sh"
  run 'cd /data/topic && LD_LIBRARY_PATH=/data/topic/lib timeout 600 ./run_on_board.sh'; echo "exit $?"
} > "$W/07-board-image-selftest.txt" 2>&1
{
  echo "== state_reader started first, then state_writer"
  run 'cd /data/topic && export LD_LIBRARY_PATH=/data/topic/lib; rm -f /dev/shm/MB_DDF_V2_SHM /dev/shm/sem.MB_DDF_V2_SHM_sem
       ./state_reader > reader.txt 2>&1 & R=$!; sleep 0.5; ./state_writer; echo "writer exit $?"; wait $R; echo "reader exit $?"
       echo "--- reader: $(grep -c "^read()  cycle" reader.txt) lines of read() with data, $(grep -c "^wait()  cycle" reader.txt) lines of wait() with data, $(grep -c "nothing new" reader.txt) time-outs of wait(); wait() and the end:"; grep "^wait()\|^took" reader.txt'
  echo "== event_reader started first, then event_writer"
  run 'cd /data/topic && export LD_LIBRARY_PATH=/data/topic/lib
       ./event_reader > events.txt 2>&1 & R=$!; sleep 1; ./event_writer; echo "writer exit $?"; wait $R; echo "reader exit $?"; cat events.txt'
  echo "== afterwards"
  run 'rm -f /dev/shm/MB_DDF_V2_SHM /dev/shm/sem.MB_DDF_V2_SHM_sem; echo "left in /dev/shm: $(ls /dev/shm | wc -l)"; echo "kernel messages about faults: $(dmesg | grep -c -i -E "oops|BUG:|segfault|Call trace|Unable to handle")"; systemctl --failed --no-legend | wc -l'
} > "$W/08-board-image-examples.txt" 2>&1
touch "$V/stop"; wait $VMD
tail -1 "$V/vmd.log" >> "$W/08-board-image-examples.txt"
pgrep -a qemu-system && echo "a VM is still running" || echo "VM stopped"
grep -E "^RESULT|ALL PASSED|^exit|FAILED" "$W/07-board-image-selftest.txt"
cat "$W/08-board-image-examples.txt"

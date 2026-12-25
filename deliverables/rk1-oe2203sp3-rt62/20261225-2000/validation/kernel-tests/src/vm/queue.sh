#!/bin/bash
# queue.sh: runs the lines of queue.txt one after the other (one VM at a time); lines may be added while it runs.
cd $REPO; K=tmp/irtos-1.2.1-beta; n=0
while pgrep -x qemu-system-aar > /dev/null; do sleep 2; done
while :; do n=$((n + 1)); line=$(sed -n "${n}p" $K/queue.txt); [ -n "$line" ] || { [ -e $K/queue.end ] && break; n=$((n - 1)); sleep 3; continue; }
  s=$(date +%s); echo "$(date +%T) start: ${line:0:110}" >> $K/queue.log; eval "$line"; echo "$(date +%T) exit $? after $(( $(date +%s) - s )) s: ${line:0:110}" >> $K/queue.log; done; echo "$(date +%T) queue ended" >> $K/queue.log

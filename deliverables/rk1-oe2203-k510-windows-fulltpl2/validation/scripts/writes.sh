#!/bin/sh
# writes.sh start | writes.sh stop PROGRAM: count the write()/writev() calls of a program by thread, with the kernel's tracing
T=/sys/kernel/tracing
case $1 in
start) mount | grep -q "$T " || mount -t tracefs nodev $T 2>/dev/null
  echo 0 > $T/tracing_on; echo > $T/trace; echo 1 > $T/options/record-tgid; echo 8192 > $T/buffer_size_kb
  echo 'id == 64 || id == 66' > $T/events/raw_syscalls/sys_enter/filter; echo 1 > $T/events/raw_syscalls/sys_enter/enable; echo 1 > $T/tracing_on ;;
stop) echo 0 > $T/tracing_on; echo 0 > $T/events/raw_syscalls/sys_enter/enable
  grep -E "\( *$2\)" $T/trace | awk '{print $1}' | sed 's/-[0-9]*$//' | sort | uniq -c | awk '{print $2, $1}'; echo > $T/trace ;;
esac

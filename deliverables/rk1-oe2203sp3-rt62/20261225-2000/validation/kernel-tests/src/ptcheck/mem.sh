#!/bin/bash
# mem.sh BATCH: page-table check, then the kernel's crash tests (LKDTM) for memory protection and reference counters
uname -v; tr ' ' '\n' < /proc/cmdline | grep -E "rodata|skew" | xargs
insmod /data/t/vm/ptcheck-$1.ko 2>/dev/null; dmesg | grep -A20 "linear map" | sed 's/^\[[^]]*\] //'
D=/sys/kernel/debug/provoke-crash/DIRECT; mountpoint -q /sys/kernel/debug || mount -t debugfs none /sys/kernel/debug
for t in WRITE_RO WRITE_RO_AFTER_INIT WRITE_KERN EXEC_DATA EXEC_STACK EXEC_KMALLOC EXEC_VMALLOC EXEC_RODATA EXEC_USERSPACE EXEC_NULL ACCESS_USERSPACE ACCESS_NULL CORRUPT_LIST_ADD CORRUPT_LIST_DEL \
         REFCOUNT_INC_OVERFLOW REFCOUNT_ADD_OVERFLOW REFCOUNT_INC_NOT_ZERO_OVERFLOW REFCOUNT_DEC_ZERO REFCOUNT_DEC_NEGATIVE REFCOUNT_DEC_AND_TEST_NEGATIVE REFCOUNT_SUB_AND_TEST_NEGATIVE \
         REFCOUNT_INC_ZERO REFCOUNT_ADD_ZERO REFCOUNT_INC_SATURATED REFCOUNT_DEC_SATURATED REFCOUNT_INC_NOT_ZERO_SATURATED REFCOUNT_DEC_AND_TEST_SATURATED; do
  dmesg -C; ( echo $t > $D ) 2>/dev/null; rc=$?; sleep 0.2
  r=$(dmesg | sed 's/^\[[^]]*\] //' | grep -E "Unable to handle|FAIL|survived|saturat|zero|Kernel text write|Internal error|kernel BUG|list_(add|del) corruption|Permission|Good|Fail|unexpected|attempting" | grep -v "Call trace" | sed -E 's/[0-9a-f]{16}/ADDR/g; s/[0-9]+$/N/' | sort -u | tr '\n' '|' | cut -c1-260)
  echo "$t: exit $rc  $r"
done

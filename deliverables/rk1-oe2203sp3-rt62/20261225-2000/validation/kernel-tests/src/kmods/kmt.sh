#!/bin/bash
# kmt.sh KO_DIR: load each of the kernel's own test modules once; lock torture; every shipped driver module; one line per test
cd /data/t; D=$1; uname -v; bad() { dmesg | grep -ciE "\bfail(ed|ure)?\b|WARNING:|BUG:|Oops|expected|error" ; }
last() { dmesg | sed -E 's/^\[ *[0-9.]+\] //' | grep -vE "loading out-of-tree|tainting kernel|module verification" | tail -${1:-1} | tr '\n' '|' | cut -c1-150; }
for m in test_bitops test_bitmap test_hash test_hexdump test_ida test-kstrtox test_list_sort test_memcat_p test_min_heap test_overflow test_printf test_siphash test_sort test-string_helpers test_string test_strscpy test_uuid test_xarray globtest crc32test atomic64_test percpu_test rbtree_test interval_tree_test test_blackhole_dev test_free_pages test_meminit test_stackinit test_user_copy test_rhashtable; do
  dmesg -C; timeout 120 insmod $D/$m.ko 2> /tmp/e; rc=$?; echo "$m: insmod $rc, lines with fail/warning/error $(bad); $(last)"; rmmod ${m//-/_} 2> /dev/null; done
dmesg -C; insmod $D/test_static_key_base.ko && insmod $D/test_static_keys.ko; echo "test_static_keys: insmod $?, $(bad)"; rmmod test_static_keys test_static_key_base
dmesg -C; insmod $D/test-ww_mutex.ko 2> /dev/null; echo "test-ww_mutex: $?, $(bad); $(last 2)"; rmmod test_ww_mutex 2> /dev/null
insmod $D/torture.ko
for t in spin_lock spin_lock_irq rw_lock rw_lock_irq mutex_lock ww_mutex_lock rtmutex_lock rwsem_lock percpu_rwsem_lock; do dmesg -C; insmod $D/locktorture.ko torture_type=$t stat_interval=2 onoff_interval=1 onoff_holdoff=1 2> /tmp/e || cat /tmp/e; sleep 6; rmmod locktorture 2> /dev/null
  echo "locktorture $t: $(dmesg | grep -oE "End of test: [A-Z_]+|Writes:  Total: [0-9]+" | tail -2 | tr '\n' ' ') warnings $(dmesg | grep -cE 'WARNING:|BUG:|!!!')"; done; rmmod torture
grep -c processor /proc/cpuinfo; echo "drivers:"; dmesg -C
for m in $(cd /lib/modules/$(uname -r) && find . -name '*.ko*' | sed 's|.*/||; s/\.ko.*//' | sort); do modprobe $m 2> /tmp/e; a=$?; modprobe -r $m 2>> /tmp/e; echo "  $m: load $a, unload $? $(tr '\n' ' ' < /tmp/e | cut -c1-150)"; done
echo "kernel messages with errors while loading drivers: $(dmesg | grep -cE 'WARNING:|BUG:|Oops|Unknown symbol|disagrees')"
python3 -I /data/t/$D/../alg.py

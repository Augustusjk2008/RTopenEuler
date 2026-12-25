#!/bin/bash
# build.sh KERNEL_BUILD NAME: the kernel's own test modules, built as external modules for that kernel -> ko.NAME/
K=$(dirname "$(realpath "$0")"); R=$(realpath $K/../../..); B=$(realpath $1); N=$2; source "$HOME/.local/evb7-tools/env.sh"
X=$R/openeuler-sbc-sig/scripts/build/openeuler_gcc_arm64le/bin/aarch64-openeuler-linux-gnu-; S=$B/src; T=$K/b.$N; rm -rf $T $K/ko.$N; mkdir -p $T/lib $T/tools/testing/selftests $T/torture $K/ko.$N
cp $S/tools/testing/selftests/kselftest_module.h $T/tools/testing/selftests/
L="test_bitmap test_bitops test_blackhole_dev test_hash test_hexdump test_ida test-kstrtox test_list_sort test_memcat_p test_meminit test_min_heap test_overflow test_printf test_rhashtable test_siphash test_sort test_stackinit test_static_key_base test_static_keys test_string test-string_helpers test_strscpy test_user_copy test_uuid test_xarray test_free_pages percpu_test rbtree_test interval_tree_test globtest crc32test atomic64_test"
for f in $L; do cp $S/lib/$f.c $T/lib/; done; cp $S/lib/crc32defs.h $T/lib/ 2>/dev/null; cp $S/kernel/torture.c $S/kernel/rcu/rcutorture.c $S/kernel/locking/locktorture.c $S/kernel/locking/test-ww_mutex.c $S/kernel/rcu/rcu.h $T/torture/
for f in $L; do echo "obj-m += $f.o"; done > $T/lib/Kbuild; echo "ccflags-y += -Wno-error -I$S/lib" >> $T/lib/Kbuild
echo "obj-m += torture.o locktorture.o test-ww_mutex.o" > $T/torture/Kbuild; echo "ccflags-y += -I$S/kernel/rcu -I$S/kernel/locking -I$S/kernel" >> $T/torture/Kbuild
for d in lib torture; do make -k -j3 -C $S O=$B/out M=$T/$d ARCH=arm64 CROSS_COMPILE=$X KBUILD_MODPOST_WARN=1 modules > $T/$d.log 2>&1; done
grep -hE "error:|undefined!" $T/*.log | sort | uniq -c | head -30; find $T -name '*.ko' -exec cp {} $K/ko.$N/ \; ; ls $K/ko.$N | wc -l

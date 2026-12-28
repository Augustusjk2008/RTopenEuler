#!/bin/bash
# func.sh BUILD_DIR [LIB_DIR] [options of mbddf_selftest]: functional suite of a build, private segment, fresh every run
B=$1 L=${2:-$1}; shift; shift
export MB_DDF_SHM_NAME=/MB_DDF_SELFTEST_$$_F LD_LIBRARY_PATH=$L
ini=$(mktemp); printf '[dds]\nshared_memory_mib = 64\ndefault_topic_ring_kib = 256\n' > $ini
timeout 300 $B/mbddf_selftest --config $ini "$@"; rc=$?
rm -f $ini /dev/shm$MB_DDF_SHM_NAME /dev/shm/sem.${MB_DDF_SHM_NAME#/}_sem /tmp/_${MB_DDF_SHM_NAME#/}.init.lock
exit $rc

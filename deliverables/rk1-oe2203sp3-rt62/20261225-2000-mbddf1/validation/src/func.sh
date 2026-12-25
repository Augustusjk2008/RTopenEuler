#!/bin/bash
# func.sh BUILD_DIR [options of mbddf_selftest]: functional suite of a native build, private segment
W=$REPO/tmp/mbddf-1.2.1
export MB_DDF_SHM_NAME=/MB_DDF_SELFTEST_$$_F LD_LIBRARY_PATH=$1
ini=$(mktemp); printf '[dds]\nshared_memory_mib = 64\ndefault_topic_ring_kib = 256\n' > $ini
$1/mbddf_selftest --config $ini "${@:2}"; rc=$?
rm -f $ini /dev/shm$MB_DDF_SHM_NAME /dev/shm/sem.${MB_DDF_SHM_NAME#/}_sem /tmp/_${MB_DDF_SHM_NAME#/}.init.lock
exit $rc

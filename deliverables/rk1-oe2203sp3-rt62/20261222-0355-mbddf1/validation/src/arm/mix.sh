#!/bin/sh
# mix.sh: programs of 1.1.0 and 1.2.0 on one segment must refuse each other with a clear message
cd /data/t; export MB_DDF_SHM_NAME=/MB_DDF_MIX_$$
for o in "1.1.0 1.2.0" "1.2.0 1.1.0"; do set -- $o
  rm -f /dev/shm/*MB_DDF_MIX_$$*
  echo "segment created by $1: $(LD_LIBRARY_PATH=$PWD/lib-$1 ./killwait-$1 run 3)"
  echo "then a $2 program:"; LD_LIBRARY_PATH=$PWD/lib-$2 timeout 20 ./killwait-$2 run 3 2>&1 | sed 's/^/   /'
done
rm -f /dev/shm/*MB_DDF_MIX_$$*

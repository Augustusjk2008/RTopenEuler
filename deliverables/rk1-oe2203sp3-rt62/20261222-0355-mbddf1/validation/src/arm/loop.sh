#!/bin/sh
# loop.sh COUNT MODE: exitlog; every run must print its 100 last lines and exit with 0
export MB_DDF_SHM_NAME=/MB_DDF_EXIT_$$; bad=0; short=0; i=0
while [ $i -lt $1 ]; do
  timeout 30 ./exitlog-1.2.0 $2 > exit.$2.txt 2>&1; rc=$?
  [ $rc = 0 ] || { bad=$((bad+1)); echo "exit code $rc: $(grep -v 'last line\|busy' exit.$2.txt | head -3)"; }
  [ "$(grep -c 'last line' exit.$2.txt)" = 100 ] || short=$((short+1))
  rm -f /dev/shm/*MB_DDF_EXIT_$$*; i=$((i+1))
done
echo "exit $2: $1 runs, $bad with an error, $short with lines missing"

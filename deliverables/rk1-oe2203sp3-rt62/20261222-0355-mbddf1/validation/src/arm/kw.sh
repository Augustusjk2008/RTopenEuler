#!/bin/sh
# kw.sh VERSION: waiting subscribers are killed, then a new program uses the topic
export MB_DDF_SHM_NAME=/MB_DDF_KW_$$ LD_LIBRARY_PATH=$PWD/lib-$1
for sig in KILL TERM; do
  rm -f /dev/shm/*MB_DDF_KW_$$*
  echo "$1 SIG$sig: fresh: $(./killwait-$1 run 20)"
  for i in 1 2 3; do ./killwait-$1 victim > /dev/null & p=$!; sleep 1.5; kill -$sig $p; wait $p 2>/dev/null; done
  echo "$1 SIG$sig: after 3 waiting subscribers were ended: $(./killwait-$1 run 20)"
done
rm -f /dev/shm/*MB_DDF_KW_$$*

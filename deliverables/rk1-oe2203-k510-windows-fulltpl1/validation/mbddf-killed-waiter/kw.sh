cd /data/kw; chmod +x killwait; export LD_LIBRARY_PATH=.
/lib64/libc.so.6 | head -1; uname -r
try() { # try LABEL SIGNAL [extra process keeps the segment open]
  rm -f /dev/shm/MB_DDF_V2_SHM /dev/shm/sem.MB_DDF_V2_SHM*
  echo "== $1"
  ./killwait run 20                       # fresh segment: works
  ./killwait victim > v.log & p=$!; sleep 1.5; kill -$2 $p; wait $p 2>/dev/null
  ./killwait run 20                       # a new program after the victim is gone
  echo "   segment removed, once more:"; rm -f /dev/shm/MB_DDF_V2_SHM /dev/shm/sem.MB_DDF_V2_SHM*
  ./killwait run 20
}
try "waiting subscriber killed by SIGKILL (debugger stop, crash)" KILL
try "waiting subscriber ended by SIGTERM without a handler (redeploy)" TERM
ls -la /dev/shm

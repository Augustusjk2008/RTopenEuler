#!/bin/sh
# oldapp.sh PROGRAM KIND...: PROGRAM with the library lib-KIND, while a helper publishes sensor samples without a
# checksum (rt-control reads them, so the library's warning is written by that real-time thread).
# Which threads call write()?
T=/sys/kernel/tracing; app=$1; shift
cd /data/t || exit 1
mount | grep -q "$T " || mount -t tracefs nodev $T 2>/dev/null
echo 0 > $T/tracing_on; echo > $T/trace; echo 1 > $T/options/record-tgid; echo 8192 > $T/buffer_size_kb
echo 'id == 64 || id == 66' > $T/events/raw_syscalls/sys_enter/filter
echo 1 > $T/events/raw_syscalls/sys_enter/enable; echo 1 > $T/tracing_on
for k in "$@"; do
    d=/data/t/app-$k; rm -rf $d; mkdir -p $d/lib; cp $app $d/app_$k; cp lib-$k/libMB_DDF.so.1 $d/lib/; cp nosum-1.1.0 $d/nosum
    ( cd $d; export MB_DDF_SHM_NAME=/MB_DDF_APP_$k
      LD_LIBRARY_PATH=$d/lib ./nosum > ready.txt 2>&1 & n=$!
      while ! grep -q ready ready.txt; do sleep 0.2; done
      ./app_$k run 5 > app.txt 2>&1 & p=$!; echo $p > pid.txt
      wait $p; echo $? > rc.txt; touch stop; wait $n )
done
echo 0 > $T/tracing_on; echo 0 > $T/events/raw_syscalls/sys_enter/enable; cat $T/trace > trace.txt
for k in "$@"; do
    d=/data/t/app-$k; p=$(cat $d/pid.txt)
    echo "== $(basename $app) with library $k: exit code $(cat $d/rc.txt); warning on line $(grep -n 'without checksum' $d/app.txt | cut -d: -f1 | tr '\n' ' ')of $(wc -l < $d/app.txt); write() calls by thread:"
    grep -E "\( *$p\)" trace.txt | awk '{print $1}' | sed 's/-[0-9]*$//' | sort | uniq -c | awk '{printf "   %s=%s", $2, $1}'; echo
done
rm -f /dev/shm/*MB_DDF_APP_*

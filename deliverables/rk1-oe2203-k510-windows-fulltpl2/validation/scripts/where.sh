#!/bin/bash
# where.sh: with a stuck terminal and after SIGTERM, where is every thread of the template? Debug program built by the Windows tools
# (wine/d/work/proj), gdbserver of the sysroot package on the board image (VM=vm2), the Windows gdb.exe under Wine.
cd "$(dirname "$0")" || exit 1; T=$PWD; export VM=${VM:-vm2}; V=$T/../$VM; W=$T/wine/d; ARM=$(ls -d $T/../../arm-gnu-11.3/windows/*mingw*)
./vm.sh run 'rm -rf /data/dbg; mkdir -p /data/dbg/lib; rm -f /dev/shm/*MB_DDF*'
./vm.sh put $W/work/proj/build/aarch64/app/Debug/rk1_app stuck.py $W/tc/rk1-sysroot/board/gdbserver /data/dbg; ./vm.sh put $W/work/proj/libs/lib/libMB_DDF.so.1 /data/dbg/lib
./vm.sh run 'chmod +x /data/dbg/rk1_app /data/dbg/gdbserver; python3 /data/dbg/stuck.py /data/dbg/rk1_app' > where-out.txt 2>&1 & B=$!
ssh -N -i $V/home/.ssh/id_ed25519 -o UserKnownHostsFile=$V/home/.ssh/known_hosts -o IdentitiesOnly=yes -p $(sed 's/[^0-9]//g' $V/vm.json) -L 127.0.0.1:23451:127.0.0.1:2345 root@127.0.0.1 & S=$!
for i in $(seq 120); do grep -q "threads left" where-out.txt && break; sleep 0.5; done; sleep 1.5
docker run --rm --network host -v "$W":/mnt/d -v "$ARM":"/mnt/d/Program Files (x86)/Arm GNU Toolchain aarch64-none-linux-gnu/11.3 rel1":ro -v "$T/wine-home":/home/wine \
  --user "$(id -u):$(id -g)" -e HOME=/home/wine -e WINEDEBUG=-all -e WINEPREFIX=/home/wine/p-where rk1-wine-test:20261203 bash -c '
  wineboot -i > /dev/null 2>&1; ln -sfn /mnt/d "$WINEPREFIX/dosdevices/d:"
  timeout 60 wine "D:\Program Files (x86)\Arm GNU Toolchain aarch64-none-linux-gnu\11.3 rel1\bin\aarch64-none-linux-gnu-gdb.exe" -nx -batch -ex "set sysroot D:/tc/rk1-sysroot/sysroot" \
    -ex "set solib-search-path D:/work/proj/libs/lib" -ex "set print frame-arguments none" -ex "file D:/work/proj/build/aarch64/app/Debug/rk1_app" -ex "target remote 127.0.0.1:23451" -ex "thread apply all bt 16" -ex detach
  wineserver -k; rm -rf "$WINEPREFIX"' > where-bt.txt 2>&1
wait $B; kill $S; cat where-out.txt; ./vm.sh run 'rm -rf /data/dbg /dev/shm/*MB_DDF*'

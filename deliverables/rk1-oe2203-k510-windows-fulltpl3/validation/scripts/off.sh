#!/bin/bash
# off.sh TEMPLATE_ZIP OLD_SYSROOT: the template with set(RK1_DEPLOY_MB_DDF OFF), built and run on the board image; then the error with an old sysroot package
cd "$(dirname "$0")" || exit 1; T=$PWD; P=$T/off-proj; B=mb_ddf-1.2.1-rk1-aarch64
rm -rf $P $P.x; python3 -I -m zipfile -e $1 $P.x; mv $P.x/rk1-app-template-full $P; rmdir $P.x
./ps.sh $P build.ps1 release > off-1.log 2>&1; echo "ON: exit $?, libs/lib: $(ls $P/libs/lib)"
sed -i 's/set(RK1_DEPLOY_MB_DDF ON)/set(RK1_DEPLOY_MB_DDF OFF)/' $P/config/user-libraries.cmake; ./ps.sh $P build.ps1 release > build-off.log 2>&1; echo "OFF: exit $?"
{ echo "## build.ps1 release with set(RK1_DEPLOY_MB_DDF OFF) in config/user-libraries.cmake, after a build with ON"; cat build-off.log
  echo; echo "## libs/lib after the build: $(ls $P/libs/lib | grep . || echo '(empty)')"
  echo "## SHA-256 of the program: $(sha256sum < $P/build/aarch64/app/Release/rk1_app | cut -d' ' -f1)"
  echo "## readelf -d (NEEDED MB_DDF, run paths)"; readelf -d $P/build/aarch64/app/Release/rk1_app | grep -E 'MB_DDF|PATH'
  echo; echo "## on the 20261225-2000 board image (QEMU)"
  ./vm.sh run "rm -rf /data/off /data/ob; mkdir -p /data/off/lib /data/ob; rm -f /dev/shm/*MB_DDF* /etc/ld.so.conf.d/mb_ddf.conf; ldconfig"; ./vm.sh put $P/build/aarch64/app/Release/rk1_app /data/off; ./vm.sh put ../out-final/$B.tar.gz /data/ob
  ./vm.sh run "cd /data/off && chmod +x rk1_app; echo '== OFF build, MB_DDF not installed'; ./rk1_app run 3; echo \"exit \$?\"; echo '== install.sh'; cd /data/ob && tar -xzf $B.tar.gz && $B/install.sh
    echo '== OFF build, MB_DDF installed'; cd /data/off; ldd rk1_app | grep MB_DDF; ./rk1_app run 6 > out.txt 2>&1; echo \"exit \$?\"; grep -E 'shared memory layout|recorded|Real-time report' out.txt
    echo '== OFF build next to a lib/libMB_DDF.so.1 left by an earlier deployment'; cp /usr/local/lib64/libMB_DDF.so.1 lib/; ldd rk1_app | grep MB_DDF
    /data/ob/$B/uninstall.sh; rm -rf /data/off /data/ob /dev/shm/*MB_DDF*"; } 2>&1 | sed 's/\x1b\[[0-9;]*m//g; s/\r$//' > deploy-off.txt
sed -i 's/set(RK1_DEPLOY_MB_DDF OFF)/set(RK1_DEPLOY_MB_DDF ON)/' $P/config/user-libraries.cmake; rm -rf $P/build
sed "s|^export RK1_SYSROOT=[^ ]*|export RK1_SYSROOT=$2|" ps.sh > ps-old.sh; chmod +x ps-old.sh; ./ps-old.sh $P build.ps1 debug > build-old-sysroot.log 2>&1; echo "old sysroot package: exit $?"; rm -f ps-old.sh

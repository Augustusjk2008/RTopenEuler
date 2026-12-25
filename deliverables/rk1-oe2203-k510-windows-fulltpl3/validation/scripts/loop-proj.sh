#!/bin/bash
# loop-proj.sh: a copy of the project sp/p/full in which the real-time thread rt-control enters an endless loop in its 6000th cycle
cd "$(dirname "$0")/../sp/p" || exit 1; rm -rf loop; cp -a full loop; rm -rf loop/build
python3 - <<'P'
p = 'loop/src/app/motor_loop.cpp'; b = open(p, 'rb').read(); key = b'void MotorLoop::control() {'
assert b.count(key) == 1; nl = b'\r\n' if b'\r\n' in b else b'\n'
b = b.replace(key, key + nl + b'    static int cycles = 0; if (++cycles == 6000) for (;;) asm volatile("");  // test: never returns' ); open(p, 'wb').write(b)
P
../../tpl/ps.sh "$PWD/loop" build.ps1 release > ../../tpl/build-loop.log 2>&1; echo "loop: exit $?, warnings $(grep -ci 'warning:' ../../tpl/build-loop.log)"

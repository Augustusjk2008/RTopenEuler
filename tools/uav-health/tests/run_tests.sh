#!/usr/bin/env bash
# Builds the component for this PC and runs all its tests, one program after the other (about 30 s).
#   run_tests.sh OUT [--asan | --tsan]
# OUT: a folder outside this source tree; it is emptied. --asan: with AddressSanitizer and UndefinedBehaviorSanitizer,
# --tsan: with ThreadSanitizer. CMake 3.13 or newer from CMAKE or PATH, JOBS=N compilers at a time (default 3).
set -Eeuo pipefail

HERE=$(cd -- "$(dirname -- "$0")/.." && pwd -P)
usage() { sed -n '2,5s/^# \{0,1\}//p' "$0" >&2; exit 2; }
[[ $# -ge 1 && $# -le 2 && $1 != -* ]] || usage
mkdir -p "$1"
OUT=$(cd -- "$1" && pwd -P)
[[ $OUT != / && $OUT != "$HOME" && $OUT/ != "$HERE"/* && $HERE/ != "$OUT"/* ]] || { echo "run_tests.sh: OUT must be a folder of its own outside $HERE" >&2; exit 2; }
CMAKE=${CMAKE:-$(command -v cmake || true)}
[[ -n $CMAKE ]] || { echo "run_tests.sh: no cmake in PATH; set CMAKE" >&2; exit 2; }
JOBS=${JOBS:-3}

sanitizer="" run=()
case ${2:-} in
"") ;;
--asan) sanitizer="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g" ;;
--tsan) sanitizer="-fsanitize=thread -fno-omit-frame-pointer -g"
        run=(setarch "$(uname -m)" -R) ;;   # ThreadSanitizer does not cope with the address layout of new kernels
*) usage ;;
esac

rm -rf "$OUT/build"
"$CMAKE" -S "$HERE" -B "$OUT/build" -DRK1_UAV_HEALTH_BUILD_TESTS=ON -DCMAKE_CXX_FLAGS="$sanitizer -Werror" > "$OUT/cmake.log"
"$CMAKE" --build "$OUT/build" --parallel "$JOBS" > "$OUT/build.log" || { cat "$OUT/build.log" >&2; exit 1; }
echo "build: ok"
cd "$OUT/build"
export LD_LIBRARY_PATH=$OUT/build

[[ -z $sanitizer ]] || export RK1_HEALTH_SANITIZER=1
if [[ -z $sanitizer ]]; then
    python3 -I "$HERE/tests/test_workflows.py"
    bash "$HERE/tests/check_library.sh" libRK1_UAV_Health.so
    # The example of the README, with something for the functions that belong to the application
    { echo '#include <errno.h>'
      echo 'static int cycles; static int keep_running(void) { return cycles < 3; }'
      echo 'static void wait_for_next_period(void) { } static void do_control_work(void) { ++cycles; }'
      sed -n '/^```c$/,/^```$/{/^```/!p}' "$HERE/README.md"; } > example.c
    cc -std=c11 -D_GNU_SOURCE -Wall -Wextra -pedantic -Werror -I"$HERE/include" example.c -L. -lRK1_UAV_Health -o example
    RK1_UAV_HEALTH_SOCKET=/nonexistent/socket ./example
    echo "example of the README: ok"
    for standard in c99 c11 c17; do
        [[ $standard == c99 ]] && define=(-D_GNU_SOURCE -Wno-pedantic) || define=(-D_GNU_SOURCE -pedantic)
        cc -std=$standard -Wall -Wextra -Wstrict-prototypes -Werror "${define[@]}" -I"$HERE/include" "$HERE/tests/c_test.c" \
            -L. -lRK1_UAV_Health -o c_test
        ./c_test
    done
fi
"${run[@]}" ./health_logic_test
"${run[@]}" ./health_client_test
"${run[@]}" python3 "$HERE/tests/service_test.py" "$OUT/build"
echo "uav-health: all tests passed${2:+ (${2#--})}"

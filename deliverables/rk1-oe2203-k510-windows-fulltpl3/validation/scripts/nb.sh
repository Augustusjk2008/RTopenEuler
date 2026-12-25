#!/bin/bash
# nb.sh OUT FLAGS... : native parallel build of the template app (and MB_DDF, same flags) for host-side tests
R=$REPO; T=$R/tools/rk1-app-template-full/src; O=$R/tmp/mbddf-1.2.1/tpl/obj-$1; out=$R/tmp/mbddf-1.2.1/tpl/$1; shift; mkdir -p $O
export R T O; printf '%s\n' $(cd $T && find . -name '*.cpp' -printf '%P ') | xargs -P 6 -I{} sh -c 'g++ -std=c++20 -Wall -Wextra -pedantic -Wshadow -Wconversion '"$*"' -I$T -isystem $R/tools/mb_ddf -c $T/{} -o $O/$(echo {} | tr / _).o' || exit 1
printf '%s\n' $(cd $R/tools/mb_ddf && find MB_DDF -name '*.cpp') | xargs -P 6 -I{} sh -c 'o=$O/lib_$(echo {} | tr / _).o; [ $o -nt $R/tools/mb_ddf/{} ] || g++ -std=c++20 '"$*"' -I$R/tools/mb_ddf -DMB_DDF_VERSION="\"1.2.1\"" -w -c $R/tools/mb_ddf/{} -o $o' || exit 1
g++ "$@" $O/*.o -pthread -o $out && echo "built $out"

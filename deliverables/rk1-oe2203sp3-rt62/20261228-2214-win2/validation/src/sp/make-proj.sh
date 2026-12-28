#!/bin/bash
# make-proj.sh TEMPLATE_ZIP DEST INCLUDE_DIR_AS_SEEN_BY_CMAKE ARM_BIN SYSROOT_PKG
# A test project from the template: MB_DDF on, a shared library in libs/, an extra include folder.
set -e; T=$(mktemp -d)
zip=$1; dest=$2; inc=$3; arm=$4; pkg=$5
rm -rf "$dest" && python3 -I -m zipfile -e "$zip" $T/ && mv $T/rk1-app-template "$dest"
cd "$dest"
sed -i 's/\r$//' config/user-libraries.cmake config/user-includes.cmake
sed -i 's|set(RK1_USE_MB_DDF OFF)|set(RK1_USE_MB_DDF ON)|' config/user-libraries.cmake
sed -i "s|set(RK1_USER_INCLUDE_DIRS \"\")|set(RK1_USER_INCLUDE_DIRS \"$inc\")|" config/user-includes.cmake
mkdir -p libs/include libs/lib extra/inc
printf '#ifdef __cplusplus\nextern "C"\n#endif\nint rk1_twice(int x);\n' > libs/include/twice.h
printf '#define EXTRA_VALUE 5\n' > extra/inc/extra.h
printf 'int rk1_twice(int x) { return 2 * x; }\n' > $T/twice.c
"$arm/aarch64-none-linux-gnu-gcc" "@$pkg/rk1-c.rsp" -shared -fPIC -Wl,-soname,libtwice.so.1 $T/twice.c -o libs/lib/libtwice.so
cat > src/extra.cpp <<'EOC'
#include "twice.h"
#include "extra.h"
#include <cstdio>
struct Report { Report() { std::printf("libs/ and user include: twice(%d) = %d\n", EXTRA_VALUE, rk1_twice(EXTRA_VALUE)); } } report;
EOC

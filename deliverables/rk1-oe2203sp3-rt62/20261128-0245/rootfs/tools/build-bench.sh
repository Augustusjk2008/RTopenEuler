#!/bin/bash
# Rebuild the RT latency binary from an independently hash-locked source archive.
set -Eeuo pipefail
: "${RK1_WORK:?}" "${RK1_DELIVERY:?}" "${CROSS_COMPILE:?absolute prefix of the SP3 cross toolchain}"
work=$(mktemp -d "$(realpath "$RK1_WORK/rootfs")/rt-tests-build.XXXXXX")
delivery=$(realpath "$RK1_DELIVERY/rootfs")
builder=${RK1_BUILDER_IMAGE:-sha256:6d547165c1a6dab57fd84ce7e55ed161d91212d8b9ce743db263999051aab3f2}
mkdir -p "$work/sysroot" "$delivery/bench-tools"
src="$delivery/bench-src/rt-tests-2.3.tar.gz"
echo "43eacd76945db265b681cb2b7f0835d84ce9bceeaa9443ff31bfce59030d9abf  $src" | sha256sum -c -
tar -xzf "$src" -C "$work"
docker run --rm --network none -v "$delivery:/delivery:ro" -v "$work/sysroot:/stage" \
   --entrypoint bash "$builder" -c '
    set -euo pipefail
    key=/etc/pki/rpm-gpg/RPM-GPG-KEY-openEuler
    echo "006e79d37c10e74c24df6d07c4efc4176515cec009daa5ed493b06f5b6ef39c1  $key" | sha256sum -c -
    rpm --dbpath /tmp/keys --initdb; rpm --dbpath /tmp/keys --import "$key"
    cd /stage
    while IFS=$'\''\t'\'' read -r name hash size url; do
      file="/delivery/rpms/${url##*/}"
      echo "$hash  $file" | sha256sum -c -
      sig=$(rpmkeys --dbpath /tmp/keys -Kv "$file")
      grep -E "Signature, key ID [[:xdigit:]]+: OK" <<< "$sig"
      rpm2cpio "$file" | cpio -id --quiet
    done < <(tail -n +2 /delivery/bench-build.lock.tsv; grep "^numactl-libs-" /delivery/bench.lock.tsv)'
make -C "$work/rt-tests-2.3" -j2 CROSS_COMPILE="$CROSS_COMPILE" \
    CFLAGS="--sysroot=$work/sysroot -B$work/sysroot/usr/lib64/ -O2 -g -ffile-prefix-map=$work=." \
    LDFLAGS="--sysroot=$work/sysroot -L$work/sysroot/usr/lib64 -Wl,--dynamic-linker=/lib/ld-linux-aarch64.so.1" PYLIB=/usr/lib/python3.9/site-packages cyclictest
"${CROSS_COMPILE}objcopy" --only-keep-debug "$work/rt-tests-2.3/cyclictest" "$delivery/bench-tools/cyclictest.debug"
"${CROSS_COMPILE}strip" -o "$delivery/bench-tools/cyclictest" "$work/rt-tests-2.3/cyclictest"
"${CROSS_COMPILE}objcopy" --add-gnu-debuglink="$delivery/bench-tools/cyclictest.debug" "$delivery/bench-tools/cyclictest"
install -m 0644 "$work/rt-tests-2.3/COPYING" "$delivery/bench-tools/COPYING.rt-tests"

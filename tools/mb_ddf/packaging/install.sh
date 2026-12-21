#!/bin/bash
# Install libMB_DDF on the RK1 (run as root): the library goes to /usr/local/lib64 and is
# registered with the dynamic loader; the example configuration goes to /etc/mb_ddf.
#   ./install.sh                     install
#   PREFIX=/opt/mb_ddf ./install.sh  install below another prefix
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
PREFIX=${PREFIX:-/usr/local}
LIBDIR=$PREFIX/lib64
[ "$(id -u)" -eq 0 ] || { echo "install.sh: run as root" >&2; exit 1; }
[ "$(uname -m)" = aarch64 ] || { echo "install.sh: this package is for AArch64 (RK1)" >&2; exit 1; }
mkdir -p "$LIBDIR" /etc/mb_ddf
cp -fP "$HERE"/lib/libMB_DDF.so* "$LIBDIR"/
echo "$LIBDIR" >/etc/ld.so.conf.d/mb_ddf.conf
ldconfig
cp -f "$HERE/etc/dds.ini.example" /etc/mb_ddf/dds.ini.example
echo "installed $(readlink -f "$LIBDIR/libMB_DDF.so.1")"
ldconfig -p | grep 'libMB_DDF.so.1 ' || { echo "install.sh: the loader does not see libMB_DDF.so.1" >&2; exit 1; }
if [ -e /etc/mb_ddf/dds.ini ]; then
    echo "configuration: /etc/mb_ddf/dds.ini"
else
    echo "configuration: built-in defaults (128 MiB segment, 1 MiB per topic); see /etc/mb_ddf/dds.ini.example"
fi

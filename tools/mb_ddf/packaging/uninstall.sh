#!/bin/bash
# Remove what install.sh installed (run as root). /etc/mb_ddf/dds.ini is kept if you created one.
set -euo pipefail
PREFIX=${PREFIX:-/usr/local}
LIBDIR=$PREFIX/lib64
[ "$(id -u)" -eq 0 ] || { echo "uninstall.sh: run as root" >&2; exit 1; }
rm -f "$LIBDIR"/libMB_DDF.so* /etc/ld.so.conf.d/mb_ddf.conf /etc/mb_ddf/dds.ini.example
rmdir /etc/mb_ddf 2>/dev/null || true
ldconfig
echo "removed libMB_DDF from $LIBDIR"

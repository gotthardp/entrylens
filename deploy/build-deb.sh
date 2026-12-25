#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
#
# Makes the .deb package from the staging folder STAGE, which `make deb` fills before it runs this
# script: adds the control files from debian/, and packs it.
#
#   build-deb.sh STAGE VERSION OUTPUT_FOLDER
set -eu

stage=$(cd "$1" && pwd)
version=$2
out=$3
debian=$(cd "$(dirname "$0")" && pwd)/debian
arch=$(dpkg --print-architecture)

# In KiB; apt shows it as the space needed.
size=$(du -sk --apparent-size "$stage" | cut -f1)

install -d "$stage/DEBIAN"

# Shared library dependencies of the binary, e.g. "libc6 (>= 2.34), libgcc-s1 (>= 4.2)". The warning
# "diversions involved" is harmless: it is about how Ubuntu's libc6 installs the dynamic loader.
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/debian"
printf 'Source: entrylens\n\nPackage: entrylens\nArchitecture: any\n' > "$tmp/debian/control"
depends=$(cd "$tmp" && dpkg-shlibdeps -O "$stage/usr/bin/entrylens" | sed -n 's/^shlibs:Depends=//p')
[ -n "$depends" ] || { echo "no library dependencies found" >&2; exit 1; }

sed -e "s/@VERSION@/$version/" -e "s/@ARCH@/$arch/" -e "s/@SIZE@/$size/" -e "s/@DEPENDS@/$depends/" \
    "$debian/control" > "$stage/DEBIAN/control"
install -m 644 "$debian/conffiles" "$stage/DEBIAN/conffiles"
install -m 755 "$debian/postinst" "$debian/prerm" "$debian/postrm" "$stage/DEBIAN/"

dpkg-deb --root-owner-group --build "$stage" "$out/entrylens_${version}_$arch.deb"

#!/usr/bin/env bash
set -euo pipefail
VERSION=${1:?usage: build-deb.sh <VERSION>}
if ! [[ "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+ ]]; then
  echo "bad version: $VERSION" >&2
  exit 1
fi
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
# ldd gate: a missing lib here means the package would break on user machines.
if ldd build/tauriel | grep -q 'not found'; then
  echo "unresolved shared libraries in build/tauriel" >&2
  exit 1
fi
rm -rf stage && DESTDIR="$PWD/stage" cmake --install build --prefix /usr
mkdir -p stage/DEBIAN dist
# dpkg-shlibdeps needs a package context to compute Depends from the
# real shared libs the binary loads inside this container.
mkdir -p debian
printf 'Source: tauriel\nSection: utils\nPriority: optional\nMaintainer: Warga Slowy <wargaslowy@users.noreply.github.com>\n\nPackage: tauriel\nArchitecture: amd64\n' > debian/control
DEPS=$(dpkg-shlibdeps -O -e"$PWD/stage/usr/bin/tauriel" | sed 's/^shlibs:Depends: //')
if [ -z "$DEPS" ]; then echo "empty Depends from dpkg-shlibdeps" >&2; exit 1; fi
cat > stage/DEBIAN/control <<EOF
Package: tauriel
Version: $VERSION
Architecture: amd64
Maintainer: Warga Slowy <wargaslowy@users.noreply.github.com>
Section: utils
Priority: optional
Depends: $DEPS
Description: Linux system monitor dashboard
 A black and white system monitor with CPU, memory, storage,
 network and GPU sections.
EOF
dpkg-deb --build --root-owner-group stage "dist/tauriel_${VERSION}_amd64.deb"
echo "built dist/tauriel_${VERSION}_amd64.deb"

#!/usr/bin/env bash
set -euo pipefail
VERSION=${1:?usage: build-arch.sh <VERSION>}
if ! [[ "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+ ]]; then
  echo "bad version: $VERSION" >&2
  exit 1
fi
REPO_ROOT=$PWD
STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
cp packaging/arch/PKGBUILD "$STAGE/"
sed -i "s/@VERSION@/$VERSION/" "$STAGE/PKGBUILD"
# makepkg refuses root, so stage in /tmp and hand it to the builder user.
ln -s "$REPO_ROOT" "$STAGE/repo"
chown -R builder "$STAGE"
runuser -u builder -- bash -c "cd \"$STAGE\" && makepkg -f --noconfirm -d"
mkdir -p dist
mv "$STAGE"/tauriel-"$VERSION"-*.pkg.tar.zst dist/
echo "built dist/$(basename "$STAGE"/tauriel-"$VERSION"-*.pkg.tar.zst)"

#!/bin/sh
# Builds .deb packages: build.sh [source-tarball]. Without one, a tarball is made from this checkout first.
set -eu

HERE="$(cd "$(dirname "$0")" && pwd)"
DIST="$HERE/../dist"
TARBALL="${1:-$("$HERE/../Common/make-source-tarball.sh" "$DIST" | tail -n1)}"
TARBALL="$(cd "$(dirname "$TARBALL")" && pwd)/$(basename "$TARBALL")"

NAME="$(basename "$TARBALL" .tar.gz)"
VERSION="${NAME#noobwarrior-}"
WORK="$DIST/debian-build"
rm -rf "$WORK"
mkdir -p "$WORK"

cp "$TARBALL" "$WORK/noobwarrior_$VERSION.orig.tar.gz"
tar -xzf "$TARBALL" -C "$WORK"
cp -r "$HERE/debian" "$WORK/$NAME/debian"

cat > "$WORK/$NAME/debian/changelog" <<CHANGELOG
noobwarrior ($VERSION-1) unstable; urgency=medium

  * Snapshot build.

 -- ${DEBFULLNAME:-noobWarrior Developers} <${DEBEMAIL:-noobwarrior@localhost}>  $(date -R)
CHANGELOG

(cd "$WORK/$NAME" && dpkg-buildpackage -us -uc -b)
mv "$WORK"/*.deb "$DIST/"
ls "$DIST"/*.deb

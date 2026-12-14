#!/bin/sh
# Builds .rpm packages: build.sh [source-tarball]. Without one, a tarball is made from this checkout first.
set -eu

HERE="$(cd "$(dirname "$0")" && pwd)"
DIST="$HERE/../dist"
TARBALL="${1:-$("$HERE/../Common/make-source-tarball.sh" "$DIST" | tail -n1)}"
TARBALL="$(cd "$(dirname "$TARBALL")" && pwd)/$(basename "$TARBALL")"

NAME="$(basename "$TARBALL" .tar.gz)"
VERSION="${NAME#noobwarrior-}"
TOP="$DIST/rpmbuild"
rm -rf "$TOP"
mkdir -p "$TOP/SOURCES" "$TOP/SPECS"

cp "$TARBALL" "$HERE/../Common/noobwarrior.sysusers" "$TOP/SOURCES/"
sed "s/^%global nwversion .*/%global nwversion $VERSION/" "$HERE/noobwarrior.spec" > "$TOP/SPECS/noobwarrior.spec"

rpmbuild --define "_topdir $TOP" -bb "$TOP/SPECS/noobwarrior.spec"
find "$TOP/RPMS" -name '*.rpm' -exec mv -t "$DIST/" {} +
ls "$DIST"/*.rpm

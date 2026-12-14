#!/bin/sh
# Builds noobwarrior-<version>.tar.gz with Git LFS files and a pre-filled CPM cache, so Debian and RPM builds work offline.
# Usage: make-source-tarball.sh [output-dir]   (prints the tarball path on the last line)
set -eu

SRC="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$(mkdir -p "${1:-$SRC/Ports/dist}" && cd "${1:-$SRC/Ports/dist}" && pwd)"

MISSING="$(git -C "$SRC" lfs ls-files 2>/dev/null | sed -n 's/^[0-9a-f]* - //p' \
    | git -C "$SRC" check-attr --stdin filter | sed -n 's/: filter: lfs$//p')"
if [ -n "$MISSING" ]; then
    echo "Some Git LFS files are not checked out. Run 'git lfs pull' first." >&2
    exit 1
fi

BASE="$(tr -d '\r' < "$SRC/Core/Include/NoobWarrior/Macros.h" | sed -n 's/^#define NOOBWARRIOR_VERSION "\(.*\)"/\1/p')"
VERSION="${BASE}~git$(git -C "$SRC" log -1 --format=%cd --date=format:%Y%m%d).$(git -C "$SRC" rev-parse --short=8 HEAD)"
NAME="noobwarrior-$VERSION"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
STAGE="$WORK/$NAME"
mkdir "$STAGE"

git -C "$SRC" ls-files -z --cached --others --exclude-standard | (cd "$SRC" && tar --null -T - -cf -) | tar -xf - -C "$STAGE"
rm -rf "$STAGE/build" "$STAGE/.cache" "$STAGE/Ports/dist"

echo "Fetching CPM dependencies..." >&2
cmake -S "$STAGE" -B "$WORK/configure" $(cat "$SRC/Ports/Common/cmake-options.txt") \
      -DNOOBWARRIOR_TARGET_QTGUI=OFF >&2
cmake -S "$STAGE" -B "$WORK/configure" -DNOOBWARRIOR_TARGET_QTGUI=ON >&2 || \
    echo "Qt6 not found here; GUI-only dependencies (if any) were not prefetched." >&2

echo "$VERSION" > "$STAGE/Ports/VERSION"
tar --exclude-vcs -C "$WORK" -czf "$OUT/$NAME.tar.gz" "$NAME"
echo "$OUT/$NAME.tar.gz"

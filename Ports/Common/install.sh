#!/bin/sh
# Stages a finished build into a package root: install.sh <build-dir> <destdir>
set -eu

BUILD="$1"
DEST="$2"
SRC="$(cd "$(dirname "$0")/../.." && pwd)"
COMMON="$SRC/Ports/Common"
OPTDIR=/opt/noobwarrior

wrapper() {
    install -d "$DEST/usr/bin"
    printf '#!/bin/sh\nexec %s/%s "$@"\n' "$OPTDIR" "$1" > "$DEST/usr/bin/$1"
    chmod 755 "$DEST/usr/bin/$1"
}

install -d "$DEST$OPTDIR"
cp -r "$SRC/AppDistribution/." "$DEST$OPTDIR/"
find "$DEST$OPTDIR" -type d -exec chmod 755 {} +
find "$DEST$OPTDIR" -type f -exec chmod 644 {} +
install -m755 "$BUILD/NoGui/noobwarrior" "$DEST$OPTDIR/noobwarrior"
wrapper noobwarrior

install -Dm644 "$COMMON/noobwarrior.service" "$DEST/usr/lib/systemd/system/noobwarrior.service"
install -Dm644 "$COMMON/noobwarrior-user.service" "$DEST/usr/lib/systemd/user/noobwarrior.service"
install -Dm644 "$COMMON/noobwarrior.sysusers" "$DEST/usr/lib/sysusers.d/noobwarrior.conf"
install -Dm644 "$SRC/LICENSE" "$DEST/usr/share/licenses/noobwarrior/LICENSE"

install -Dm755 "$BUILD/QtGui/noobwarrior-gui" "$DEST$OPTDIR/noobwarrior-gui"
wrapper noobwarrior-gui
install -Dm644 "$COMMON/noobwarrior-gui.desktop" "$DEST/usr/share/applications/noobwarrior-gui.desktop"
install -Dm644 "$SRC/QtGui/Resources/images/icon1024.png" "$DEST/usr/share/pixmaps/noobwarrior.png"

#!/bin/sh
# Installs or updates MCU2-Model-Manager from an unpacked release package. Runs on the car, as root:
#
#   sh MCU2-Model-Manager/install.sh
#
# Keeps existing downloaded models and settings under /home/thirdparty/apviz-models/data. Starts nothing.
set -eu

SRC="$(cd "$(dirname "$0")" && pwd)"
DEST="${DEST:-/home/thirdparty/apviz-models}"
STAGE="$DEST/incoming"

die() { echo "ERROR: $*" >&2; exit 1; }

[ "$(id -u)" = 0 ] || die "run this as root on the car."
[ "$(uname -m)" = x86_64 ] || die "this is not an Intel MCU2 (found $(uname -m))."
[ "$DEST" != /home/thirdparty/apviz-models ] || [ -d /usr/tesla/UI ] || die "run this on the car, not on your computer."

cd "$SRC"
sha256sum -c SHA256SUMS >/dev/null || die "the package is damaged; download and copy it again."

umask 022
mkdir -p "$DEST"
rm -rf "$STAGE"
mkdir "$STAGE"
trap 'rm -rf "$STAGE"' EXIT
cp -R bin scripts factory webapp SHA256SUMS "$STAGE/"
cd "$STAGE"
sha256sum -c SHA256SUMS >/dev/null || die "copying to $DEST failed; is the disk full?"

mkdir -p "$DEST/bin" "$DEST/scripts" "$DEST/factory" "$DEST/webapp/tesla.apvizmodels"
chmod 644 bin/* scripts/* factory/* webapp/tesla.apvizmodels/*
for f in bin/* scripts/* factory/* webapp/tesla.apvizmodels/*; do mv -f "$f" "$DEST/$f"; done

echo "Installed to $DEST."
echo "Start the app:"
echo "  sh $DEST/scripts/start.sh"
echo "First time only (or after a car reboot), register the menu icon (screen goes black for ~10 s, Park only):"
echo "  sh $DEST/scripts/register.sh"

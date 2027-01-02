#!/usr/bin/env bash
# Packs build/ into dist/MCU2-Model-Manager-<version>.tar.gz for a release.
set -euo pipefail
cd "$(dirname "$0")/.."

VERSION="$(sed -nE 's/^project\(.* VERSION ([0-9.]+).*/\1/p' CMakeLists.txt)"
[ -n "$VERSION" ]
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
P="$WORK/MCU2-Model-Manager"
mkdir -p "$P/bin" "$P/scripts" "$P/factory" "$P/webapp" "$P/licenses"
strip -o "$P/bin/apviz-modelsd" build/apviz-modelsd
strip -o "$P/bin/apviz-models-shell" build/apviz-models-shell

for limit in GLIBC_2.41 GLIBCXX_3.4.33; do
    newest="$(readelf -V "$P"/bin/* | grep -oE "${limit%%_*}_[0-9.]+" | sort -uV | tail -1)"
    [ "$(printf '%s\n' "$newest" "$limit" | sort -V | tail -1)" = "$limit" ] || {
        echo "ERROR: needs $newest, the car has $limit" >&2; exit 1; }
done

cp deploy/{start,stop,register,probe,probe-tire}.sh "$P/scripts/"
cp -r factory/* "$P/factory/"
cp -r webapp/tesla.apvizmodels "$P/webapp/"
cp deploy/install.sh "$P/"
cp LICENSE "$P/licenses/"
(cd "$P" && find bin scripts factory webapp -type f | LC_ALL=C sort | xargs sha256sum > SHA256SUMS)

mkdir -p dist
OUT="dist/MCU2-Model-Manager-$VERSION.tar.gz"
tar -C "$WORK" --owner=0 --group=0 --numeric-owner -czf "$OUT" MCU2-Model-Manager
echo "$OUT"

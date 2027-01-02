#!/usr/bin/env bash
# From the development machine: ./deploy/install-to-car.sh [ssh host]. Copies only, starts nothing.
set -euo pipefail
cd "$(dirname "$0")/.."
HOST=${1:-car-ssh}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T"/{bin,scripts,webapp}
strip -o "$T/bin/apviz-modelsd" build/apviz-modelsd
strip -o "$T/bin/apviz-models-shell" build/apviz-models-shell
cp deploy/{start,stop,register,probe}.sh "$T/scripts/"
cp -r factory "$T/"
cp -r webapp/tesla.apvizmodels "$T/webapp/"
(cd "$T" && find . -type f ! -name SHA256SUMS -print0 | xargs -0 sha256sum > SHA256SUMS)
# The tunnel can be very slow: what has arrived is kept, run it again to go on.
rsync -rz --checksum --inplace --partial --delete --timeout=120 -e 'ssh -o BatchMode=yes -o ConnectTimeout=60' "$T/" "$HOST:/home/thirdparty/apviz-models.incoming/"
ssh -o BatchMode=yes "$HOST" 'set -e; D=/home/thirdparty/apviz-models; umask 022
    cd $D.incoming; sha256sum -c SHA256SUMS >/dev/null
    chown -R root:root .; mkdir -p $D/bin $D/scripts $D/factory $D/webapp/tesla.apvizmodels
    for f in $(sed "s/^[0-9a-f]* *//" SHA256SUMS); do mv -f "$f" "$D/$f"; done
    cd $D; rm -rf /home/thirdparty/apviz-models.incoming /home/thirdparty/apviz-models/incoming; echo "installed in $D"'

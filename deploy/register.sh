#!/bin/sh
# On the car, as root: puts the icon into the app menu. The menu is only read when QtCar starts, so the
# centre screen goes black for some 10 s unless --no-restart is given.
set -eu
APP=/home/thirdparty/apviz-models/webapp/tesla.apvizmodels
TARGET=/usr/tesla/UI/assets/web-apps
if ! grep -q " $TARGET " /proc/mounts; then # CarPlay normally has done this
    S=/run/thirdparty/web-apps
    rm -rf /run/thirdparty/web-apps; mkdir -p $S
    cp -a $TARGET/. $S/
    mount --bind $S $TARGET
fi
rm -rf /usr/tesla/UI/assets/web-apps/tesla.apvizmodels
cp -a "$APP" $TARGET/tesla.apvizmodels
chmod -R a+rX $TARGET/tesla.apvizmodels
echo "[apviz-models] icon registered"
[ "${1:-}" = --no-restart ] && exit 0
sv restart /service/qtcar >/dev/null; sleep 10
pidof QtCar >/dev/null && echo "[apviz-models] the screen is back" || { echo "[apviz-models] QtCar did not come back" >&2; exit 1; }

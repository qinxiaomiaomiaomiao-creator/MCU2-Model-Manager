#!/bin/sh
# On the car, as root: (re)starts the "车辆模型" app. After a reboot of the car it also puts the chosen model back,
# as soon as the car is parked. Does not touch the menu, see register.sh.
set -eu
PATH=$PATH:/sbin:/usr/sbin:/usr/local/bin:/usr/bin:/bin; export PATH LC_ALL=C

HOME_DIR=/home/thirdparty/apviz-models
RUN=/run/thirdparty/apviz-models

sh "$HOME_DIR/scripts/stop.sh" >/dev/null 2>&1 || true

mkdir -p "$RUN"
chmod 755 /run/thirdparty "$RUN"
for f in apviz-modelsd apviz-models-shell; do # /home does not allow execution
    cp "$HOME_DIR/bin/$f" "$RUN/$f.new"; chmod 755 "$RUN/$f.new"; mv -f "$RUN/$f.new" "$RUN/$f"
done
[ ! -s "$RUN/log" ] || mv -f "$RUN/log" "$RUN/log.1"

cat > "$RUN/keep.sh" <<'KEEP'
#!/bin/sh
# Starts it again if it dies. Exit code 0: it was told to end.
trap 'kill $P 2>/dev/null; wait $P; exit 0' TERM INT
while :; do
    "$@" & P=$!
    if wait $P; then exit 0; fi
    sleep 3
done
KEEP
export DISPLAY=:0
[ ! -f /home/tesla/.Xauthority ] || export XAUTHORITY=/home/tesla/.Xauthority
# Whatever is started over SSH shares 200 MB of memory with udevd and is killed when that is used up.
setsid sh -c '
    echo $$ > /sys/fs/cgroup/memory/tasks
    echo $$ > '"$RUN"'/pid
    renice -n 0 $$ >/dev/null 2>&1 || true
    exec taskset -c 0,2,3 sh '"$RUN"'/keep.sh "$@"
' apviz-models "$RUN/apviz-modelsd" --home "$HOME_DIR" --run-dir "$RUN" </dev/null >>"$RUN/log" 2>&1 &
sleep 1
kill -0 "$(cat "$RUN/pid")" && echo "[apviz-models] started (log: $RUN/log)"

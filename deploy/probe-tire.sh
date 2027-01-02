#!/bin/sh
# On the car, as root; changes nothing and writes no file there. Why does the tire card not show the model's picture?
# Prints states, sizes and checksums only: no picture, no plate, no VIN, no readings.
#   ssh root@<car> sh -s < deploy/probe-tire.sh > tire.txt
PATH=$PATH:/sbin:/usr/sbin:/usr/local/bin:/usr/bin:/bin; export PATH LC_ALL=C
R=${ROOT:-}
H=$R/home/thirdparty/apviz-models
G=$R/home/godot/.Tesla/data/AssetGen
sum() { sha256sum < "$1" 2>/dev/null | cut -c1-16; }
main() {
    echo "== manager"; grep '  bin/apviz-modelsd$' "$H/SHA256SUMS" 2>/dev/null; cat "$H/data/state/look.json" 2>/dev/null | head -c 400; echo
    echo "== prepared copies"; ls -ln "$R/run/thirdparty/apviz-models/look/tire" 2>&1 | head -20
    echo "== manifests with tire pictures"; grep -rlE '"tire" *:' "$H/data" 2>/dev/null | sed "s|^$H/||" | head
    me=$(readlink /proc/self/ns/mnt)
    for p in $(pidof QtCar); do
        ns=$(readlink "/proc/$p/ns/mnt")
        echo "== centre display $p: up $(ps -o etime= -p "$p" 2>/dev/null | tr -d ' '), same mounts as this shell: $([ "$ns" = "$me" ] && echo yes || echo no), root $(readlink "/proc/$p/root")"
        echo "mounts it sees:"; grep -E 'AssetGen|styles-common|skin-common' "/proc/$p/mountinfo" | cut -d' ' -f4,5 | sed 's|AssetGen/[^/]*/|AssetGen/*/|'
    done
    echo "== pictures: here / as the centre display sees them"
    n=0
    for d in "$G"/*/; do
        n=$((n + 1))
        for l in day night; do
            f=${d}$l/TrackMode.png; [ -f "$f" ] || continue
            echo "configuration $n $l: $(sum "$f") $(stat -c '%s %y' "$f" | cut -d. -f1)"
            for p in $(pidof QtCar); do echo "    centre display: $(sum "/proc/$p/root${f#"$R"}")"; done
        done
        [ -f "${d}success_sentinel" ] && echo "configuration $n complete: $(stat -c %y "${d}success_sentinel" | cut -d. -f1)"
    done
    echo "== done"
}
main </dev/null # read completely before anything starts

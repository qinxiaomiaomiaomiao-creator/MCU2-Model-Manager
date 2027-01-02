#!/bin/sh
# On the car, as root: ends the app. The model on the screen stays.
RUN=/run/thirdparty/apviz-models
P=$(cat "$RUN/pid" 2>/dev/null) || exit 0
kill -0 "$P" 2>/dev/null || exit 0
kill -TERM "$P"
i=0; while kill -0 "$P" 2>/dev/null && [ $i -lt 40 ]; do i=$((i+1)); sleep 0.2; done
kill -KILL "$P" 2>/dev/null
rm -f "$RUN/pid"
echo "[apviz-models] stopped"

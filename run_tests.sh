#!/bin/bash
set -e

# If no display is present, start broadway daemon on a free port
if [ -z "$DISPLAY" ] && [ -z "$WAYLAND_DISPLAY" ]; then
    broadwayd :10 &
    BROADWAY_PID=$!
    trap "kill $BROADWAY_PID 2>/dev/null || true" EXIT
    sleep 0.5
    export GDK_BACKEND=broadway
    export BROADWAY_DISPLAY=:10
fi

python3 -m unittest discover tests -v

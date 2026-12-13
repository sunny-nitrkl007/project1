#!/bin/sh
#
# Stop DemoApp.

DAEMON=${START_STOP_DAEMON:-/sbin/start-stop-daemon}

exec "${DAEMON}" \
    --stop \
    --oknodo \
    --pidfile /run/demo_app.pid \
    --retry=TERM/30/KILL/5

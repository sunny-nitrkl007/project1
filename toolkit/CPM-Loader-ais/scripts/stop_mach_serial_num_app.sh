#!/bin/sh
#
# Stop MachSerialNumApp. SIGTERM first: the app writes any MSN it has already
# received to the robot file during cleanup before it exits.

DAEMON=${START_STOP_DAEMON:-/sbin/start-stop-daemon}

exec "${DAEMON}" \
    --stop \
    --oknodo \
    --pidfile /run/mach_serial_num.pid \
    --retry=TERM/30/KILL/5

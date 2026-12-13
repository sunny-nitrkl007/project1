#!/bin/sh
#
# Start MachSerialNumApp. Run by monit (service MachSerialNumApp in
# lps_apps_launch.monitrc), which is started/stopped by select_scenario.sh:
# MachSerialNumApp runs whenever the robot file does not hold CAT99999.

export AMENT_PREFIX_PATH=/opt/CPM
APP_DIR=/opt/CPM
CONFIG_DIR=${APP_DIR}/config
DAEMON=${START_STOP_DAEMON:-/sbin/start-stop-daemon}
PIDFILE=/run/mach_serial_num.pid

[ -x "${APP_DIR}/bin/MachSerialNumApp" ] || { echo "Missing ${APP_DIR}/bin/MachSerialNumApp" >&2; exit 1; }
[ -f "${CONFIG_DIR}/MachSerialNumApp.yaml" ] || { echo "Missing ${CONFIG_DIR}/MachSerialNumApp.yaml" >&2; exit 1; }

exec "${DAEMON}" \
    --start \
    --oknodo \
    --background \
    --make-pidfile \
    --pidfile "${PIDFILE}" \
    --exec "${APP_DIR}/bin/MachSerialNumApp" \
    -- \
    --instance MachSerialNumApp \
    --ros-args \
    --params-file "${CONFIG_DIR}/MachSerialNumApp.yaml"

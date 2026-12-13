#!/bin/sh
#
# Start DemoApp. Run by monit (service DemoApp in lps_apps_launch.monitrc),
# which is started/stopped by select_scenario.sh: DemoApp runs only when the
# robot file holds CAT99999. Cycle rate, logger and scheduler settings come
# from DemoApp.yaml.

export AMENT_PREFIX_PATH=/opt/CPM
APP_DIR=/opt/CPM
CONFIG_DIR=${APP_DIR}/config
DAEMON=${START_STOP_DAEMON:-/sbin/start-stop-daemon}
PIDFILE=/run/demo_app.pid

[ -x "${APP_DIR}/bin/DemoApp" ] || { echo "Missing ${APP_DIR}/bin/DemoApp" >&2; exit 1; }
[ -f "${CONFIG_DIR}/DemoApp.yaml" ] || { echo "Missing ${CONFIG_DIR}/DemoApp.yaml" >&2; exit 1; }

exec "${DAEMON}" \
    --start \
    --oknodo \
    --background \
    --make-pidfile \
    --pidfile "${PIDFILE}" \
    --exec "${APP_DIR}/bin/DemoApp" \
    -- \
    --instance DemoApp \
    --ros-args \
    --params-file "${CONFIG_DIR}/DemoApp.yaml"

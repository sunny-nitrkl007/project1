#!/bin/sh
#
# Scenario selector for the monit-launched apps. Run by monit every 2 cycles
# (check program cpm_scenario in lps_apps_launch.monitrc).
#
#   robot file = CAT99999          -> scenario "demo":       DemoApp runs, MachSerialNumApp stopped
#   anything else / empty / absent -> scenario "production":  MachSerialNumApp runs, DemoApp stopped
#
# CAT99999 is the demo MSN in ApplicationTable.rb ("99999" => ..., "demo"); the
# same literal is used by AisJhm2DataServer and LpsSaWeighApp.
#
# The script only acts when the wanted scenario, or the monit daemon running it,
# differs from what it last applied (/run/cpm_scenario, cleared on reboot). So it
# applies once per boot, again after a monit restart (both apps are
# 'onreboot nostart', so a restarted monit runs neither), and again when the robot
# file changes. Exit status is non-zero only when a monit command fails, which
# makes monit raise an alert.

ROBOT_FILE=${CPM_ROBOT_FILE:-/opt/appdata/CPM/etc/robot}
STATE_FILE=${CPM_SCENARIO_STATE_FILE:-/run/cpm_scenario}
MONIT_BIN=${CPM_MONIT_BIN:-/opt/CPM/bin/monit}
MONIT_CONFIG=${CPM_MONIT_CONFIG:-/opt/CPM/config/monitrc}
DEMO_MSN=CAT99999

log() {
    echo "cpm_scenario: $*"
    logger -t cpm_scenario "$*" 2>/dev/null || true
}

# First word of the first line; read strips surrounding whitespace and still sets
# msn when the file has no trailing newline.
msn=""
if [ -r "${ROBOT_FILE}" ]; then
    read -r msn _ < "${ROBOT_FILE}" || true
fi

if [ "${msn}" = "${DEMO_MSN}" ]; then
    wanted=demo
    stop_app=MachSerialNumApp
    start_app=DemoApp
else
    wanted=production
    stop_app=DemoApp
    start_app=MachSerialNumApp
fi

# monit runs this script directly, so the parent is the monit daemon.
monit_pid=${PPID}

current=""
applied_by=""
if [ -r "${STATE_FILE}" ]; then
    read -r current applied_by _ < "${STATE_FILE}" || true
fi

[ "${wanted}" = "${current}" ] && [ "${monit_pid}" = "${applied_by}" ] && exit 0

log "robot='${msn}': applying scenario '${wanted}' (was '${current:-none}'): stop ${stop_app}, start ${start_app}"

if ! "${MONIT_BIN}" -c "${MONIT_CONFIG}" stop "${stop_app}"; then
    log "monit stop ${stop_app} failed"
    exit 1
fi

if ! "${MONIT_BIN}" -c "${MONIT_CONFIG}" start "${start_app}"; then
    log "monit start ${start_app} failed"
    exit 1
fi

echo "${wanted} ${monit_pid}" > "${STATE_FILE}"
exit 0

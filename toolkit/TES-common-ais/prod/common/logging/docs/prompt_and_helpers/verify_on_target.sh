#!/bin/bash
# Runs on the A7H4 target or arm64 simulation (NOT on the x86 build host).
# Exercises the open verification items of docs/requirements.md section 7 for one app
# and prints PASS/FAIL/INFO per check.
#
# Usage: verify_on_target.sh <path/to/LpsSaJobMgrApp> [run_seconds=30] [instance=LpsSaJobMgrApp]
#   Run it from the directory where the app normally runs (e.g. after
#   `. changeCatEnvToHere.sh`) so the ROS/AIS environment is set up.
#   Extra ROS args can be passed via APP_ARGS (e.g. APP_ARGS="-p log_max_files:=2").
#
# Status: written alongside the implementation; NOT yet run on a target.
set -u

APP="${1:?usage: $0 <app binary> [seconds] [instance]}"
SECONDS_TO_RUN="${2:-30}"
INSTANCE="${3:-$(basename "${APP}")}"

LOGDIR="$(mktemp -d /tmp/cpm_verify_XXXXXX)"
export CPM_LOG_DIR="${LOGDIR}"
export CPM_LOG_MAX_SIZE_MB=1
export CPM_LOG_MAX_FILES=2
export CPM_LOG_CONSOLE=0

ROS_DEFAULT_DIR="${HOME}/.ros/log"
OLD_ROS_LOGS="$(ls "${ROS_DEFAULT_DIR}" 2>/dev/null | wc -l)"
# Ros2TaskWrapper still exports ROS_LOG_DIR=/tmp/appdata/CPM/log; ROS must not write there any more.
ROS_WRAPPER_DIR="/tmp/appdata/CPM/log"
OLD_WRAPPER_LOGS="$(ls "${ROS_WRAPPER_DIR}" 2>/dev/null | wc -l)"

fail=0
check() { # name, command...
    local name="$1"; shift
    if "$@"; then echo "PASS  ${name}"; else echo "FAIL  ${name}"; fail=1; fi
}

echo "Running ${APP} --instance ${INSTANCE} for ${SECONDS_TO_RUN}s, logs in ${LOGDIR}"
# shellcheck disable=SC2086
"${APP}" --instance "${INSTANCE}" --ros-args -p logger_threshold:=debug ${APP_ARGS:-} \
    >"${LOGDIR}/stdout.txt" 2>&1 &
PID=$!
sleep "${SECONDS_TO_RUN}"
kill -INT "${PID}" 2>/dev/null
for _ in $(seq 1 20); do kill -0 "${PID}" 2>/dev/null || break; sleep 0.5; done
kill -0 "${PID}" 2>/dev/null && { kill -TERM "${PID}"; echo "WARN  app needed SIGTERM"; }
wait "${PID}" 2>/dev/null

LOGFILE="${LOGDIR}/${INSTANCE}.log"

check "log file created (REQ-LOG-001)"            test -s "${LOGFILE}"
check "start-up banner present (REQ-LOG-008)"     grep -q "logging started" "${LOGFILE}"
# Same layout as the old ROS2 lines: {date_time_with_ms} | {severity} | {file_name}:{line_number} | {message}
# (follows RCUTILS_CONSOLE_OUTPUT_FORMAT; adjust the regex if that variable is changed).
check "line format identical to ROS2 output (REQ-LOG-006)" \
    grep -Eq '^[0-9]+\.[0-9]{3} \| (DEBUG|INFO|WARN|ERROR|FATAL) \| [^|]+:[0-9]+ \| ' "${LOGFILE}"
check "no new files in ~/.ros/log (REQ-LOG-005)" \
    test "$(ls "${ROS_DEFAULT_DIR}" 2>/dev/null | wc -l)" -le "${OLD_ROS_LOGS}"
if [ "${LOGDIR}" != "${ROS_WRAPPER_DIR}" ]; then
    check "no new files in ${ROS_WRAPPER_DIR} (REQ-LOG-005)" \
        test "$(ls "${ROS_WRAPPER_DIR}" 2>/dev/null | wc -l)" -le "${OLD_WRAPPER_LOGS}"
fi
# Live file keeps the ROS naming <App>_<pid>_<epoch ns>.log and <App>.log points to it (REQ-LOG-001)
check "live file named <App>_<pid>_<epoch>.log" \
    test "$(find "${LOGDIR}" -maxdepth 1 -type f -regextype posix-extended -regex ".*/${INSTANCE}_[0-9]+_[0-9]{10,}\.log" | wc -l)" -eq 1
check "<App>.log is a symlink to the live file" \
    test -L "${LOGFILE}"
check "disk use bounded: live + <=2 archived (REQ-LOG-002)" \
    test "$(find "${LOGDIR}" -maxdepth 2 -type f -name "${INSTANCE}_*_*.log" | wc -l)" -le 3
check "message from rclcpp/app captured (REQ-LOG-003)" \
    test "$(grep -c '|' "${LOGFILE}")" -gt 1

ROTATED="$(find "${LOGDIR}/archive" -maxdepth 1 -type f -name "${INSTANCE}_*_*.log" 2>/dev/null | wc -l)"
echo "INFO  archived files in archive/: ${ROTATED} (0 means the app did not produce >1 MB in ${SECONDS_TO_RUN}s; raise the time or log level)"
echo "INFO  files:"; ls -l "${LOGDIR}" "${LOGDIR}/archive"
echo "INFO  stdout/stderr of app: ${LOGDIR}/stdout.txt (should hold no log lines because CPM_LOG_CONSOLE=0)"

if [ "${fail}" -eq 0 ]; then echo "RESULT: ALL CHECKS PASSED"; else echo "RESULT: FAILURES (see above)"; fi
exit "${fail}"

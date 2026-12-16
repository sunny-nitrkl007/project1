#!/bin/bash
# Incremental cross build (aarch64 / A7H4) of all CPM apps, including JobMgr with cpm_logging.
# This is only the `conan build` half of `conan_build.sh build_apps`: it assumes
# `conan install` was already run once (build/build_apps exists). The Conan build
# environment is required -- plain `cmake --build` fails in ament (missing python modules).
#
# Usage: build_cross_incremental.sh        (run from anywhere)
set -euo pipefail

SSP_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../../../../.." && pwd)"
cd "${SSP_DIR}"

export TARGET_APP_VARIANT=adv
export PLATFORM=A7H4
unset PYTHONPATH AMENT_PREFIX_PATH ROS_DISTRO ROS_VERSION ROS_PYTHON_VERSION COLCON_PREFIX_PATH ROS_PACKAGE_PATH

LOG="$(mktemp)"
trap 'rm -f "${LOG}"' EXIT

conan build . \
    -pr:b=tgt_gcc_x86_64_ubuntu_workstation \
    -pr:h=tgt_gcc_arm64_guest_os_26_3_0 \
    -s:b build_type=RelWithDebInfo \
    -s:h build_type=RelWithDebInfo \
    -c:b tools.system.package_manager:mode=install \
    -c:h tools.system.package_manager:mode=install \
    -o "cpython/*:with_tkinter=False" \
    -o "cpython/*:with_curses=False" \
    -o "&:build_target=apps" \
    -of build/build_apps >"${LOG}" 2>&1 || { tail -60 "${LOG}"; echo "BUILD FAILED"; exit 1; }

# The library is built with -Werror; surface any logging-related diagnostics anyway.
grep -E "logging/.*(error|warning)" "${LOG}" || true
grep -E "Built target (cpm_logging|LpsSaJobMgrApp)" "${LOG}"
echo "Binary: ${SSP_DIR}/eta-ais/build-A7H4-adv/bin/LpsSaJobMgrApp"

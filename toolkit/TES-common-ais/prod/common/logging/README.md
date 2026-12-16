# cpm_logging

Rotating application logger for ROS2 apps. ROS2's own file logging
(`rcl_logging_spdlog`) uses a plain `basic_file_sink`: one new un-rotated file per
process start, no size cap. This library keeps the `RCLCPP_*` call sites unchanged
and routes them to spdlog with a size-based rotating sink instead.

See also: [docs/requirements.md](docs/requirements.md), [docs/detailed_design.md](docs/detailed_design.md) and
[docs/prompt_and_helpers/PROMPT.md](docs/prompt_and_helpers/PROMPT.md) (context prompt + helper scripts for continuing this work).

## How it works

- `AppLogging` (ROS-independent): custom `ArchivingFileSink`. Live file
  `<log_dir>/<AppName>_<pid>_<epoch_ns>.log` (the naming ROS2 used) plus a symlink
  `<log_dir>/<AppName>.log` to it. At the size limit the live file is moved unchanged to
  `<log_dir>/archive/` and a new one starts; the newest N archived files are kept, and files
  left by earlier runs are archived at start-up. Optional stderr sink, async
  queue (1 worker thread, `overrun_oldest`, so callers never block on file I/O),
  flush every 1 s and on `error`+.
- `Ros2LogBridge`: installs an `rcutils` output handler that forwards every
  `RCLCPP_*` / `RCUTILS_LOG_*` message to `AppLogging`, and passes
  `--disable-external-lib-logs --disable-rosout-logs` to `rclcpp::init()` so ROS
  stops writing its own files / `/rosout`.
- Severity filtering is unchanged (`logger_threshold` / `ROS2Logger::SetLogLevel`).
- Line format in ROS apps: identical to the existing ROS2 output, because the bridge calls
  `rcutils_logging_format_message` (follows `RCUTILS_CONSOLE_OUTPUT_FORMAT`, currently
  `{date_time_with_ms} | {severity} | {file_name}:{line_number} | {message}`, e.g.
  `1764636000.123 | INFO | /path/File.cpp:42 | text`). Standalone use defaults to
  `YYYY-MM-DD HH:MM:SS.mmm | level | file:line | message`.

## Enabling in an app

```cmake
if(NOT TARGET cpm_logging)
    add_subdirectory("${SSP_DIR}/CPM-Loader-ais/prod/common/logging"
                     "${CMAKE_BINARY_DIR}/cpm_logging")
endif()
target_link_libraries(<app> PRIVATE cpm_logging)
```

Linking defines `CPM_SPDLOG_LOGGING`, which activates the hooks in
`ros2wrapper/Ros2TaskWrapper.h` (`run()`); apps that do not link it are unchanged.
The Conan toolchain or `${SSP_DIR}/dependencies` supplies spdlog/fmt.

For the A7H4 Conan build, run `./conan_build.sh build_apps` from the repository
root. It deploys the Conan host dependencies to `dependencies/`, builds JobMgr
and installs `libcpm_logging.a` to `build/build_apps/lib/`. The logger is linked
statically into JobMgr; runtime deployment still requires the spdlog and fmt
shared libraries, copied by the root Makefile.

## Log directory layout

```
/opt/appdata/CPM/log/
├── LpsSaJobMgrApp.log -> LpsSaJobMgrApp_1217_1764636000123456789.log   symlink to the live file
├── LpsSaJobMgrApp_1217_1764636000123456789.log                         live: <App>_<pid>_<epoch_ns>.log
└── archive/
    ├── LpsSaJobMgrApp_1180_1764549600111222333.log                     closed files (plain text),
    └── LpsSaJobMgrApp_1217_1764630000444555666.log                     newest log_max_files kept
```

## Configuration

Defaults: `/opt/appdata/CPM/log`, 5 MB x 4 archived files per app, console on, async on.
Override with environment variables (read first) or ROS parameters (applied after
the node exists, which re-opens the logger):

| Env var               | ROS parameter     | Default                |
|-----------------------|-------------------|------------------------|
| `CPM_LOG_DIR`         | `log_dir`         | `/opt/appdata/CPM/log` |
| `CPM_LOG_MAX_SIZE_MB` | `log_max_size_mb` | 5                      |
| `CPM_LOG_MAX_FILES`   | `log_max_files`   | 4 (archived files)     |
| `CPM_LOG_CONSOLE`     | `log_console`     | true                   |
| `CPM_LOG_ASYNC`       | `log_async`       | true                   |

Disk ceiling per app = `(log_max_files + 1) * log_max_size_mb`.

## Tests and static analysis

Host unit tests (GoogleTest, no ROS, no target needed) live in `test/` and are
built by the shared aggregator in `CPM-Loader-ais/test`:

```sh
CPM-Loader-ais/scripts/run_host_tests.sh              # build + ctest + junit.xml
CPM-Loader-ais/scripts/run_host_tests.sh thread       # same, under ThreadSanitizer
```

Requires `libgtest-dev` (and `cppcheck` for the analysis step). Static analysis is
part of the same script; the existing `scripts/run_cppcheck.sh` already covers
`prod/common/logging` because it scans all of `prod`. The library itself is
compiled with `-Wall -Wextra -Werror`.

The `Ros2LogBridge` (needs `librcutils`) is not covered by the host tests; verify it
on the target/simulation with `docs/prompt_and_helpers/verify_on_target.sh`.

# cpm_logging – Software Requirements Specification

| Item | Value |
|---|---|
| Component | `cpm_logging` (`CPM-Loader-ais/prod/common/logging`) |
| Status | Draft for review |
| Applies to | ROS2 (Jazzy) based CPM/TES apps on A7H4; pilot: `LpsSaJobMgrApp` |
| Companion document | [detailed_design.md](./detailed_design.md) |

## 1. Purpose and background

ROS2 apps log through `RCLCPP_*` macros. ROS2's file logging (`rcl_logging_spdlog`)
writes through spdlog's `basic_file_sink`: one new file per process start, no size
limit, no rotation, no clean-up. On a long-running machine this grows without bound
(and the wrapper's previous log directory `/tmp/appdata/CPM/log` may be RAM-backed).
This component replaces that file logging with a size-rotated, bounded,
low-overhead logger **without changing the application's logging call sites**.

## 2. Scope

**In scope:** file/console logging of messages emitted through `RCLCPP_*` /
`RCUTILS_LOG_*`; rotation; configuration; shutdown flush; build integration; host
tests.

**Out of scope:** AIS `hub_debuglog` / legacy AIS logging; log shipping/upload;
log compression or encryption; the `/rosout` topic; SCons build files; remote log
level changes at runtime.

## 3. Definitions

| Term | Meaning |
|---|---|
| Bridge | rcutils output handler that forwards ROS log records to `AppLogging` |
| Live file | The file currently written: `<AppName>_<pid>_<epoch_ns>.log` |
| Archive | A closed live file moved to `<log_dir>/archive/` |
| App name | The node/instance name (`--instance`), sanitised for use as a file name |

## 4. Requirements

Priority: **M** = must, **S** = should. Verification: **T** = automated host unit
test, **I** = inspection/build, **D** = demonstration on target/simulation.

### 4.1 Functional

| ID | Requirement | Pri | Verif. |
|---|---|---|---|
| REQ-LOG-001 | The logger shall write each app's messages to a live file `<log_dir>/<AppName>_<pid>_<epoch_ns>.log` (the naming ROS2 uses today) and maintain a symlink `<log_dir>/<AppName>.log` to it. | M | T |
| REQ-LOG-002 | When the live file would exceed `log_max_size_mb` the logger shall close it, move it unchanged (same name, uncompressed) to `<log_dir>/archive/`, and open a new live file with a new epoch (same pid). Only the newest `log_max_files` archived files of the app shall be kept (ordered by epoch), so total disk use per app is bounded by `(log_max_files + 1) × log_max_size_mb`. Files of other apps and files not named `<AppName>_<digits>_<digits>.log` shall never be moved or deleted. | M | T |
| REQ-LOG-003 | Existing `RCLCPP_*` / `RCUTILS_LOG_*` call sites, including `*_STREAM` variants and `get_logger()` loggers, shall work unchanged and be captured. | M | D |
| REQ-LOG-004 | Severity filtering shall remain the responsibility of the existing mechanism (`logger_threshold` parameter / `ROS2Logger::SetLogLevel`); the logger shall not add a second filter. | M | I |
| REQ-LOG-005 | ROS2's own per-process log files and `/rosout` publishing shall be disabled for apps using this component. | M | D |
| REQ-LOG-006 | In ROS apps every line shall be identical to the existing ROS2 output: it is produced by `rcutils_logging_format_message` using `RCUTILS_CONSOLE_OUTPUT_FORMAT` (currently `{date_time_with_ms} \| {severity} \| {file_name}:{line_number} \| {message}`, i.e. epoch-seconds.ms timestamp, uppercase severity, full source path). Standalone (non-ROS) use shall default to `YYYY-MM-DD HH:MM:SS.mmm \| level \| file:line \| message`; messages from a logger whose name differs from the app name are then prefixed with `[name]`. | M | T (standalone) / D (ROS format) |
| REQ-LOG-007 | Severity shall map internally DEBUG→debug, INFO→info, WARN→warning, ERROR→error, FATAL→critical (used for flush decisions and the standalone format). | M | T |
| REQ-LOG-008 | A start-up banner (app, date/time, pid, limits, mode) shall be written when the logger starts. | S | T |
| REQ-LOG-009 | An optional console (stderr) sink shall be available, enabled by default. | M | T |
| REQ-LOG-010 | Pending messages shall be flushed on orderly shutdown (`Shutdown()` / end of `Ros2TaskWrapper::run`). | M | T |
| REQ-LOG-011 | Messages of severity error or higher shall be flushed promptly; all other messages shall be flushed at least every 1 s. | M | I |
| REQ-LOG-012 | If the log directory/file cannot be opened, the logger shall report it on stderr and continue with console output only; the application shall not fail to start. | M | T |
| REQ-LOG-013 | Messages emitted before the logger is initialised shall not be lost; they go to the previously installed rcutils handler. | S | I |
| REQ-LOG-014 | Live files of the app left by earlier runs (orderly shutdown or crash) shall be moved to `archive/` at start-up, so each run begins with exactly one live file; retention applies across runs. | M | T |

### 4.2 Configuration

| ID | Requirement | Pri | Verif. |
|---|---|---|---|
| REQ-CFG-001 | Defaults shall be: dir `/opt/appdata/CPM/log`, 5 MB per file, 4 archived files, console on, async on, queue 8192. | M | T |
| REQ-CFG-002 | Defaults shall be overridable by environment variables `CPM_LOG_DIR`, `CPM_LOG_MAX_SIZE_MB`, `CPM_LOG_MAX_FILES`, `CPM_LOG_CONSOLE`, `CPM_LOG_ASYNC`, read before the logger starts. | M | T |
| REQ-CFG-003 | The same settings shall be overridable per app through ROS parameters `log_dir`, `log_max_size_mb`, `log_max_files`, `log_console`, `log_async` (e.g. in `ros2_config/<App>.yaml`); a changed value shall re-initialise the logger. | M | D |
| REQ-CFG-004 | Invalid values (empty directory, non-numeric or non-positive size, negative file count) shall be ignored and the default kept. | M | T |

### 4.3 Performance and reliability

| ID | Requirement | Pri | Verif. |
|---|---|---|---|
| REQ-PRF-001 | In async mode the calling thread shall not perform file I/O or rotation; the per-call cost shall stay in the order of a few µs (reference: ~0.4 µs mean on host for formatting-free enqueue; the rcutils formatting step adds to this and is to be measured on the target). | M | D |
| REQ-PRF-002 | A full queue shall never block a caller: the oldest queued messages shall be dropped. | M | T |
| REQ-PRF-003 | Dropped messages shall be counted (`DroppedMessages()`) and reported in the log at most once per 60 s. | S | T/I |
| REQ-PRF-004 | The logger shall add at most one worker thread per process. | M | I |
| REQ-REL-001 | A logging failure (I/O error, formatting error) shall never terminate or throw into the application. | M | I |
| REQ-REL-002 | `Init()`, `Log()`, `Flush()` and `Shutdown()` shall be thread-safe, including re-initialisation while other threads are logging. | M | T (TSAN) |
| REQ-REL-003 | Messages longer than the 1 KB stack buffer shall be logged in full. | M | I |

### 4.4 Integration, build and quality

| ID | Requirement | Pri | Verif. |
|---|---|---|---|
| REQ-INT-001 | Integration shall be opt-in per app by linking CMake target `cpm_logging`; apps that do not link it shall keep stock ROS2 logging. | M | I |
| REQ-INT-002 | `Ros2TaskWrapper::run()` shall perform initialisation, bridge installation, parameter application and shutdown so apps need no code change. | M | I |
| REQ-INT-003 | spdlog/fmt shall be taken from `${SSP_DIR}/dependencies` (same binaries ROS2 uses), built with `SPDLOG_COMPILED_LIB` and `SPDLOG_FMT_EXTERNAL`; the runtime libraries shall be deployed with the app (already done by the top-level Makefile). | M | I |
| REQ-INT-004 | The component shall build in C++17 and C++20+ with the A7H4 cross compiler without warnings (`-Wall -Wextra -Werror`). | M | I |
| REQ-QUA-001 | Host unit tests shall run via `scripts/run_host_tests.sh` and produce a JUnit report. | M | T |
| REQ-QUA-002 | Tests shall pass under ThreadSanitizer and AddressSanitizer. | S | T |
| REQ-QUA-003 | cppcheck shall report no findings on `prod/common/logging`. | M | I |

## 5. Constraints and assumptions

- Target is aarch64 (A7H4) with ROS2 Jazzy from the `cate_ros2` Conan package; host tests run on x86_64.
- Real-time apps (e.g. JobMgr, `SCHED_RR`) must not block on file I/O (hence async default).
- One live file per app/instance name; two processes with the same instance name in one log directory are not supported (one would archive the other's live file).
- The log directory must be writable by the app user; persistence of `/opt/appdata/CPM/log` across reboots is a deployment property to be confirmed.

## 6. Verification and traceability

| Requirement(s) | Evidence |
|---|---|
| REQ-LOG-001/002 | `RotationTest.BoundsDiskUsageAndKeepsNewestData/{Sync,Async}` (bounded files, symlink, newest messages kept, no gaps), `AppLoggingTest.LiveFileUsesRosStyleNameAndSymlink`, `AppLoggingTest.CrashLeftoversAreArchivedAndOtherFilesUntouched` |
| REQ-LOG-014 | `AppLoggingTest.PreviousRunsAreArchivedAndRetentionApplies`, `AppLoggingTest.CrashLeftoversAreArchivedAndOtherFilesUntouched` |
| REQ-LOG-006 (standalone)/007/008/010 | `AppLoggingTest.LineFormatSeverityAndFlushOnShutdown`, `AppLoggingTest.RawPatternWritesLinesVerbatim` |
| REQ-LOG-001 (name) | `AppLoggingTest.AppNameIsSanitisedForFileName` |
| REQ-LOG-012 | `AppLoggingTest.UnwritableDirectoryFallsBackToStderr` |
| REQ-PRF-002/003 | `AppLoggingTest.QueueOverflowDropsOldestWithoutBlocking` |
| REQ-REL-002 | `AppLoggingTest.ReinitWhileOtherThreadsLog`, run under TSAN |
| REQ-CFG-001/002/004 | `LogConfigTest.*` |
| REQ-INT-004, REQ-QUA-003 | cross build log; `run_host_tests.sh` (cppcheck step) |
| REQ-LOG-003/005, REQ-LOG-006 (ROS format), REQ-CFG-003, REQ-PRF-001 | **Open – to be demonstrated on A7H4/simulation** (see §7) |

## 7. Open verification items (target/simulation)

1. `--disable-external-lib-logs --disable-rosout-logs` accepted by `rclcpp::init`; no new files appear in `~/.ros/log` or `/tmp/appdata/CPM/log` (REQ-LOG-005).
2. `RCLCPP_*` / `*_STREAM` output from JobMgr appears in `LpsSaJobMgrApp.log`, including rclcpp-internal messages (REQ-LOG-003), with lines identical in layout to the old ROS console/file lines (REQ-LOG-006).
3. YAML `log_dir` etc. re-initialise the logger (REQ-CFG-003).
4. Rotation into `archive/` observed with small limits under load; CPU of the worker thread measured (REQ-PRF-001).
5. Confirm persistence/capacity of `/opt/appdata/CPM/log` on the target.

# cpm_logging – Detailed Design

| Item | Value |
|---|---|
| Component | `cpm_logging` (`CPM-Loader-ais/prod/common/logging`) |
| Requirements | [requirements.md](./requirements.md) |
| Status | Draft for review |

## 1. Problem and decision

ROS2 (Jazzy) file logging is provided by `librcl_logging_spdlog.so`, which creates
a `spdlog::sinks::basic_file_sink` per process: no size limit, no rotation, no
clean-up, and no parameter to change that. Decision: keep the `RCLCPP_*` API and
replace what happens **behind** it. A custom rcutils output handler forwards every
record to our own spdlog logger whose file sink (`ArchivingFileSink`) keeps the ROS file naming and rotates into an `archive/` folder.

Alternatives considered:

| Option | Outcome |
|---|---|
| Rewrite ~180 call sites in JobMgr (and all other apps) to spdlog macros | Rejected: large, risky diff; loses rclcpp-internal logs; each app must be touched |
| spdlog's stock `rotating_file_sink` | Rejected as the file sink: numeric suffixes (`.1.log`), no ROS naming, no archive folder; replaced by `ArchivingFileSink` (the rest of spdlog is kept) |
| Custom `rcl_logging_*` implementation plugin | Rejected: more build/packaging complexity for the same effect |
| External logrotate on ROS files | Rejected: per-pid file names, no guaranteed tool on target, no cap between runs |
| **rcutils output-handler bridge (chosen)** | No call-site changes, captures all ROS logs, opt-in per app |

## 2. Architecture

```
 RCLCPP_INFO(...)            rclcpp / rcl internals
        │                           │
        └──────────► rcutils_log() ◄┘      (severity filter by logger level)
                          │
                 Ros2LogBridge::OutputHandler        (vsnprintf + rcutils_logging_format_message → one line)
                          │
                   AppLogging::Log()
                          │  enqueue (async) / write (sync)
          ┌───────────────┴────────────────┐
   spdlog thread_pool (1 worker, 8192)     (sync: caller thread)
          │
   ┌──────┴────────────────────────┐
   │ ArchivingFileSink             │  <log_dir>/<App>_<pid>_<epoch>.log (+ <App>.log symlink), archive/
   │ stderr_sink_mt (optional)     │
   └───────────────────────────────┘
```

### 2.1 Files

| File | Responsibility | ROS dependency |
|---|---|---|
| `LogConfig.hpp` | `LogConfig` struct, defaults, `FromEnvironment()`, equality, spdlog `pattern` (`kDefaultPattern`, `kRawPattern`) | none |
| `ArchivingFileSink.hpp` | custom spdlog sink: ROS-style live file, symlink, rotation into `archive/`, retention | none |
| `AppLogging.hpp/.cpp` | spdlog logger lifecycle and `Log()` | none |
| `Ros2LogBridge.hpp/.cpp` | rcutils handler, ROS init args, node-parameter handling | rclcpp, rcutils |
| `CMakeLists.txt` | static library `cpm_logging` | – |
| `test/` | GoogleTest host tests | none |
| `../ros2wrapper/Ros2TaskWrapper.h` | calls the above in `run()` under `CPM_SPDLOG_LOGGING` | – |

The split keeps `AppLogging` testable on the host without ROS libraries.

## 3. Detailed behaviour

### 3.1 `LogConfig`
Plain struct: `appName`, `logDir` (`/opt/appdata/CPM/log`), `maxSizeBytes` (5 MiB),
`maxFiles` (4 archived files), `console` (true), `async` (true), `queueSize` (8192), `pattern`
(`kDefaultPattern` standalone; `kRawPattern` = `%v` for the ROS bridge, see 3.3).
`FromEnvironment(appName)` applies `CPM_LOG_*` variables; invalid values are
ignored (empty dir, non-numeric/≤0 size, negative file count). `operator==`
lets the bridge detect whether a parameter change requires re-initialisation.

### 3.2 `AppLogging`
State: a process-wide `shared_ptr<Impl>` (`g_impl`) guarded by `g_implMutex`
(held only for a pointer copy); `g_initMutex` serialises `Init`/`Shutdown`.

`Impl` owns, in destruction-safe order: the `thread_pool` (declared first, so
destroyed last), the `spdlog::logger`, the app name, and the drop-report state.

**`Init(config)`**
1. Lock `g_initMutex`; shut down any existing logger (flush, unregister).
2. Sanitise `appName` to `[A-Za-z0-9_.-]` (others → `_`); create `logDir`
   (`create_directories`); build `ArchivingFileSinkMt(dir, appName, maxSize, maxFiles)` (see 3.2.1).
   On failure print the reason to stderr, set `fileOk=false`, and add the stderr
   sink so output is never silently lost.
3. Add `stderr_sink_mt` if `console` or file failed.
4. Create `async_logger` (own `thread_pool`, 1 worker, `queueSize`, policy
   `overrun_oldest`) or a plain synchronous `logger`.
5. Level `trace` (filtering is done upstream), `config.pattern`, `flush_on(err)`.
6. Register with spdlog, `flush_every(1 s)`, write the banner (it carries its own date/time because the raw pattern prints no timestamp), publish `g_impl`.
7. Return `fileOk`.

**3.2.1 `ArchivingFileSink`** (header-only, built on `spdlog::details::file_helper`)

```
<log_dir>/
├── LpsSaJobMgrApp.log -> LpsSaJobMgrApp_1217_1764636000123456789.log   symlink, re-pointed atomically
├── LpsSaJobMgrApp_1217_1764636000123456789.log                         live file: <App>_<pid>_<epoch_ns>.log
└── archive/
    ├── LpsSaJobMgrApp_1180_1764549600111222333.log                    closed files, plain text
    ├── LpsSaJobMgrApp_1217_1764630000444555666.log
    ├── LpsSaJobMgrApp_1217_1764633600777888999.log
    └── LpsSaJobMgrApp_1217_1764635000999000111.log                    (newest `log_max_files` kept)
```

- Naming matches what `rcl_logging_spdlog` produces (`%s_%i_%ld.log`); the number is the creation
  time in nanoseconds since the epoch. Archives keep their name; there is no renaming scheme.
- **Rotation:** before a write that would exceed `maxSize` (and only if the live file is non-empty)
  the sink closes the live file, moves it to `archive/`, prunes, and opens a new live file with a
  fresh epoch (same pid, strictly increasing so name order == age order), then re-points the symlink
  (create temp symlink, `rename` over the old one; best effort on filesystems without symlinks).
- **Start-up:** all regular files `<base>_<digits>_<digits>.log` in `<log_dir>` (live files of earlier
  runs, including after a crash) are moved to `archive/`; a plain regular `<base>.log` (no symlink) is
  archived as `<base>_0_<mtime_ns>.log`; then pruning runs, then the first live file is opened.
- **Pruning:** only `archive/` files named `<base>_<digits>_<digits>.log` are considered, sorted by
  (epoch, pid) newest first; everything beyond `maxArchives` is deleted. Other apps' files and
  non-matching names are never touched. Legacy ROS files with the same naming found in `<log_dir>`
  are treated like leftovers (moved, then subject to retention).
- If a move fails the file is removed, so the disk bound still holds; if opening a new live file
  fails, the next message retries.
- Compression of archives was considered and deliberately not implemented (decision: plain `.log`
  in `archive/`); it can be added to the move step later without changing the naming.
- Why custom: spdlog's stock `rotating_file_sink` uses numeric suffixes in a single directory and
  cannot keep ROS naming or an archive folder.

**`Log(severity, loggerName, file, line, function, timestamp, message)`**
Copy `g_impl`; if null return. Map severity (Debug→debug, Info→info, Warn→warn,
Error→err, Fatal→critical). If `loggerName` is non-empty and differs from the app
name the message is prefixed `[loggerName] `. Calls `logger->log(timestamp, source_loc, level, msg)`
inside `try/catch` – logging never throws. `file`/`function` pointers are stored,
not copied, by spdlog's async path, so callers must pass static strings
(`__FILE__`, `__func__`; rcutils does).

**Drop reporting.** After each call `ReportDrops` compares a steady-clock deadline
(CAS-guarded, 60 s) and, if the pool's `overrun_counter()` grew, logs one warning
with the delta and total.

**`Shutdown()`** swaps `g_impl` to null, stops the periodic flush, unregisters,
calls `flush()`; releasing the last reference joins the worker, which drains the
queue (queued messages hold the logger alive).

### 3.3 `Ros2LogBridge`
- **`Ros2LogInitArgs()`** returns `--ros-args --disable-external-lib-logs --disable-rosout-logs`,
  appended to the `rclcpp::init` argv so ROS neither opens its own file nor
  publishes `/rosout`.
- **`InstallRos2LogBridge()`** stores the current rcutils handler and installs
  `OutputHandler`. Must run **after** `rclcpp::init`, which installs rcl's own handler.
- **`MakeRos2LogConfig(app)`**: `FromEnvironment` plus `pattern = kRawPattern`.
- **`OutputHandler`** (called by rcutils with a `va_list*`): if `AppLogging` is not
  initialised, delegate to the previous handler with the original arguments
  (REQ-LOG-013). Otherwise (1) expand the message with `vsnprintf` into a 1 KB stack buffer,
  falling back to a heap string for longer messages (`va_copy` keeps the original list
  untouched); (2) build the final line with `rcutils_logging_format_message`, i.e. the same
  routine and `RCUTILS_CONSOLE_OUTPUT_FORMAT` the stock console/file output uses, so the
  layout (epoch.ms timestamp, uppercase severity, full path) is identical to today's ROS2
  lines; it is serialised with a mutex because rcutils documents it as not thread-safe; if it
  fails the plain message is logged; (3) map severity (>=50 Fatal, >=40 Error, >=30 Warn,
  >=20 Info, else Debug) and call `AppLogging::Log` with an empty logger name so the line is
  written verbatim.
- **`UninstallRos2LogBridge()`** restores the saved handler.
- **`ApplyNodeParameters(node, config)`** declares `log_dir`, `log_max_size_mb`,
  `log_max_files`, `log_console`, `log_async` (defaults = current config, skipped if
  already declared), reads them, validates like `FromEnvironment`, and calls
  `AppLogging::Init` again only if the resulting config differs.

### 3.4 Start-up and shutdown sequence (`Ros2TaskWrapper::run`)

```
parse --instance → nodeName
MakeRos2LogConfig(nodeName); AppLogging::Init                   (early logs captured)
append Ros2LogInitArgs to argv
rclcpp::init(argv)                                              (rcl installs its handler)
make AppT (node)
InstallRos2LogBridge()                                          (our handler wins)
ApplyNodeParameters(node, cfg)                                  (YAML overrides → maybe re-Init)
beforeInitialize(); initialize(); spin
cleanup(); rclcpp::shutdown()
UninstallRos2LogBridge(); AppLogging::Shutdown()                (flush + join worker)
```
All of the above is compiled only when `CPM_SPDLOG_LOGGING` is defined, i.e. when
the app links `cpm_logging`. Window note: messages logged between `rclcpp::init` and
`InstallRos2LogBridge` (inside the node constructor) go to rcl's handler (console
only, since file/rosout are disabled).

## 4. Concurrency model

| Resource | Protection |
|---|---|
| `g_impl` pointer | `g_implMutex` (pointer copy only); callers hold a `shared_ptr` copy so the logger cannot be destroyed mid-call |
| Init/Shutdown | `g_initMutex` |
| spdlog sinks | `_mt` sinks; async path has a single consumer |
| rcutils formatter | `g_formatMutex` in the bridge |
| Drop-report deadline / counter | `std::atomic` + CAS |
| Previous rcutils handler | `std::atomic` function pointer |

Free functions `std::atomic_load/store` on `shared_ptr` are deliberately not used:
they are deprecated in C++20+ and the cross compiler builds with `-Werror`.

## 5. Failure and edge-case handling

| Situation | Behaviour |
|---|---|
| Log dir cannot be created/opened | stderr message, console-only logging, `Init` returns false, app continues |
| Filesystem without symlink support | `<App>.log` symlink is skipped (best effort); live file and rotation still work |
| Disk full / write error | spdlog error handler prints to stderr (rate-limited); app unaffected |
| Queue full (slow disk, burst) | oldest queued messages dropped, caller never blocks, drop count reported ≤1/min |
| Process killed (SIGKILL/crash) | up to ~1 s of non-error messages in the queue may be lost; error+ are flushed promptly but still asynchronously |
| 3rd termination signal (`std::exit(1)` in wrapper) | static destructors run; `g_impl` release drains the queue |
| `Log` before `Init` or after `Shutdown` | ignored (bridge falls back to the previous handler) |
| Very long message | heap-formatted, logged in full |
| Re-`Init` while threads log | safe; in-flight calls finish on the old logger, which drains on release; the previous live file is archived by the new sink |

## 6. Performance

Host micro-benchmark (200k messages, same pattern):

| Variant | Mean | p99 |
|---|---|---|
| sync basic file, flush each message (≈ ROS2 today) | 932 ns | 2.6 µs |
| sync rotating, no flush | 141 ns | 1.6 µs |
| **async rotating, `overrun_oldest` (chosen)** | **376 ns** | **1.5 µs** |

The benchmark used spdlog's stock rotating sink and a fixed pattern. The shipped path adds
`rcutils_logging_format_message` (formatting + a small allocation) on the caller thread, so
the real per-call cost is higher than the table; re-measure on the target (open item).

Caller cost is format + enqueue; rotation (moving files, pruning) and flushing run on the worker.
Cost to measure on target: CPU of one extra thread, and queue memory
(8192 entries × message size).

## 7. Build integration

- `CMakeLists.txt` defines static `cpm_logging`, compiled `-Wall -Wextra -Werror`,
  linking `rclcpp::rclcpp` and `libspdlog.so`/`libfmt.so`, found using the Conan
  toolchain's search paths or `${SSP_DIR}/dependencies`, with PUBLIC definitions
  `SPDLOG_COMPILED_LIB`, `SPDLOG_FMT_EXTERNAL`, `CPM_SPDLOG_LOGGING=1`.
- For `build_target=apps`, Conan directly requires the spdlog and fmt versions
  used by ROS2. `conan_build.sh build_apps` deploys host dependencies, builds
  the apps and installs `libcpm_logging.a` under `build/build_apps/lib`.
- App usage: `add_subdirectory(...logging)` guarded by `if(NOT TARGET cpm_logging)`,
  then link `cpm_logging` before the ROS library group (done in
  `apps/LpsSaJobMgrApp/CMakeLists.txt`).
- Runtime: `libspdlog.so.1.16` and `libfmt.so.12` are already copied to the
  deployment `lib` directory by the top-level `Makefile`.

## 8. Test strategy

| Level | What | Where |
|---|---|---|
| Unit (host, x86) | rotation bounds, ROS-style naming + symlink, archive folder + retention, newest-data-kept, run-to-run and crash-leftover archiving, other-app safety, raw vs default pattern, severity, flush, fallback, overflow, re-init concurrency, config parsing (16 tests) | `test/`, run by `scripts/run_host_tests.sh` |
| Sanitizers | TSAN, ASAN | `run_host_tests.sh thread\|address` |
| Static analysis | cppcheck, `-Werror` | same script; cross build |
| Target / simulation | bridge, ROS flags, YAML overrides, rotation under load, CPU | manual checklist in requirements §7 |

Host tests are registered through `cpm_add_unit_test()` (`cmake/CpmTesting.cmake`)
and aggregated by `CPM-Loader-ais/test`, producing one JUnit report that further
components (lifecycle manager, health monitor, …) join with one `add_subdirectory`
line.

## 9. Rollout

1. **Pilot:** `LpsSaJobMgrApp` (done: links `cpm_logging`).
2. Validate on A7H4/simulation per requirements §7.
3. Enable the remaining apps by linking `cpm_logging` (Weigh, XcpServer, Demo, then
   TES-common apps – their CMake already includes the `ros2wrapper` directory).
4. Optionally add a periodic health message or ROS diagnostics with
   `DroppedMessages()`.

## 10. Risks and open points

| Risk / open point | Mitigation |
|---|---|
| `--disable-external-lib-logs` / `--disable-rosout-logs` behaviour not yet confirmed on target | Verification item 1; fallback: set `auto_initialize_logging(false)` and initialise rcutils ourselves |
| `/opt/appdata/CPM/log` persistence/capacity unknown | configurable via env/YAML; size ceiling is bounded |
| File format follows `RCUTILS_CONSOLE_OUTPUT_FORMAT` | by design (identical to legacy); the wrapper sets it today |
| Clock jumps backwards can make a newer file look older | within one run epochs are forced increasing; across runs a clock jump could prune the wrong file; acceptable, documented |
| Two processes with the same instance name in one log dir | unsupported (one would archive the other's live file) |
| Lost tail of log on hard crash | acceptable per REQ-LOG-011; sync mode (`log_async=false`) available for debugging |
| Bridge not covered by host tests (needs `librcutils` for aarch64) | target/simulation test; consider an on-target gtest stage producing JUnit |
| Same instance name in two processes | unsupported; document in deployment guide |

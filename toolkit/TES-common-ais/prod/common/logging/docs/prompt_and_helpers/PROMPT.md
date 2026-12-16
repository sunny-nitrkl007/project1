# Prompt: continue work on the `cpm_logging` component

> Use: tell the assistant *"Read `CPM-Loader-ais/prod/common/logging/docs/prompt_and_helpers/PROMPT.md`
> and then <what you want to improve>."* It contains the context, decisions, current
> state and conventions of the earlier design/implementation session, so nothing has to be re-discovered.

## 1. Role and working style
Act as a senior C++/ROS2 engineer working with the chief architect. Design first, get
approval for design/folder placement, then implement. Keep changes surgical; verify by
building and testing before claiming done; keep replies concise; don't create stray
markdown files; clean up temp files. Ask (don't guess) when a decision is the user's.

## 2. Goal and background
Apps under `CPM-Loader-ais/apps` (pilot: `LpsSaJobMgrApp`) log with `RCLCPP_*`. ROS2's
file logging (`librcl_logging_spdlog.so`, confirmed via its symbols: `spdlog::sinks::basic_file_sink`)
has **no rotation / size cap**, writes a new file per process start, and the wrapper set
`ROS_LOG_DIR=/tmp/appdata/CPM/log` (possibly RAM-backed). Goal: bounded, rotated, low-overhead
logging **without touching call sites**.

## 3. Decisions already made (do not re-litigate without reason)
| Topic | Decision |
|---|---|
| Approach | rcutils **output-handler bridge** → spdlog logger with custom `ArchivingFileSink`; not a rewrite of ~180 `RCLCPP_*` calls in JobMgr |
| Folder | `CPM-Loader-ais/prod/common/logging/` (next to `ros2wrapper/`) |
| Rotation default | 5 MB per file, 4 archived files per app (user choice; ceiling `(files+1)×size`) |
| File layout | live file keeps **ROS naming** `<App>_<pid>_<epoch_ns>.log` in `<log_dir>`; symlink `<App>.log` → live file; on size limit the live file is **moved unchanged** to `<log_dir>/archive/` and a new live file (new epoch, same pid) starts; leftovers of earlier runs/crashes are moved to `archive/` at start; newest N kept. **No compression** (user chose plain `.log`; gzip/zstd can be added to the move step later). Custom sink because spdlog's stock rotating sink can't do this. History: an earlier version used stable `<App>.log` + `<App>_<YYYYMMDD_HHMMSS>.log` archives; replaced on request |
| Line format | **identical to existing ROS2 output**: bridge uses `rcutils_logging_format_message` (follows `RCUTILS_CONSOLE_OUTPUT_FORMAT`, set by `Ros2TaskWrapper::run`: `{date_time_with_ms} \| {severity} \| {file_name}:{line_number} \| {message}`); spdlog pattern is `%v` (raw). User explicitly chose exact match |
| Default dir | `/opt/appdata/CPM/log` (user edited `LogConfig.hpp`; originally `/tmp/appdata/CPM/log`); persistence on target **unconfirmed** |
| `/rosout` | not published (`--disable-rosout-logs`) |
| Threading | async spdlog, 1 worker, queue 8192, `overrun_oldest` (JobMgr is `SCHED_RR`; callers must never block) |
| Rollout | JobMgr pilot, then all apps via `Ros2TaskWrapper`; opt-in by linking CMake target `cpm_logging` |
| Perf evidence | host benchmark (`bench_logging.cpp`): async ≈0.36–0.38 µs mean vs ≈0.9 µs for ROS2-like sync+flush (stock sink, no rcutils formatting; real cost higher, re-measure on target) |
| Tests | GoogleTest on host, aggregated in `CPM-Loader-ais/test`, one JUnit report; cppcheck + `-Werror`; TSAN/ASAN |

## 4. File map
```
CPM-Loader-ais/
  prod/common/logging/
    LogConfig.hpp        config struct, defaults, CPM_LOG_* env parsing, pattern (kDefaultPattern/kRawPattern)
    ArchivingFileSink.hpp  custom spdlog sink (ROS-style live file + symlink + archive/ + retention)
    AppLogging.hpp/.cpp  ROS-independent spdlog logger (Init/Log/Flush/Shutdown/DroppedMessages)
    Ros2LogBridge.hpp/.cpp  rcutils handler, MakeRos2LogConfig, ROS init args, ApplyNodeParameters (log_dir, log_max_size_mb, ...)
    CMakeLists.txt       static lib cpm_logging (links vendored spdlog/fmt, defines CPM_SPDLOG_LOGGING)
    README.md            usage/config table
    test/                AppLoggingTest.cpp, LogConfigTest.cpp, CMakeLists.txt (host gtest)
    docs/requirements.md, docs/detailed_design.md      (requirement IDs REQ-*, traceability)
    docs/prompt_and_helpers/  this prompt + helper scripts
  prod/common/ros2wrapper/Ros2TaskWrapper.h   run() hooks under #ifdef CPM_SPDLOG_LOGGING
  apps/LpsSaJobMgrApp/CMakeLists.txt          add_subdirectory(logging) + link cpm_logging
  cmake/CpmTesting.cmake                      cpm_add_unit_test(NAME COMPONENT SOURCES ...)
  test/CMakeLists.txt                         host-test aggregator (add one add_subdirectory per component)
  scripts/run_host_tests.sh                   build + ctest + junit.xml + cppcheck [thread|address]
```
Runtime flow: `Init` from env → append `--ros-args --disable-external-lib-logs --disable-rosout-logs`
→ `rclcpp::init` → `InstallRos2LogBridge` (must be after init) → `ApplyNodeParameters` → run → `Shutdown`.

## 5. How to build and test
| Task | Command |
|---|---|
| Host tests (+cppcheck) | `CPM-Loader-ais/scripts/run_host_tests.sh` ; `... thread` / `... address` for sanitizers |
| Cross build for A7H4 (incremental) | `docs/prompt_and_helpers/build_cross_incremental.sh` (output `eta-ais/build-A7H4-adv/bin/LpsSaJobMgrApp`) |
| Full build incl. conan install | `./conan_build.sh build_apps` from repo root |
| Verify on target/simulation | `docs/prompt_and_helpers/verify_on_target.sh <app> [secs] [instance]` (**not yet run on target**) |
| Re-measure performance | build `docs/prompt_and_helpers/bench_logging.cpp` (command in its header) |

## 6. Gotchas learned (save time)
- Plain `cmake --build` on the app build tree fails (ament needs the Conan build env); use `conan build` with `PLATFORM=A7H4 TARGET_APP_VARIANT=adv` and cleared ROS env vars.
- Conan's `apps` graph directly requires spdlog/fmt and deploys host dependencies. CMake finds the compiled libraries via the Conan toolchain or `${SSP_DIR}/dependencies` (external fmt: `SPDLOG_COMPILED_LIB`, `SPDLOG_FMT_EXTERNAL`). Those `.so` are aarch64 → host tests use header-only spdlog (`FMT_HEADER_ONLY`).
- Archive ordering relies on strictly increasing epochs (`OpenNew` forces `max(now, last+1)`); retention sorts by (epoch, pid). Name sorting of equal-width numbers is used only in tests.
- Two processes with the same instance name in one log dir are unsupported (one archives the other's live file). Legacy ROS files with the same naming in `<log_dir>` are treated as leftovers.
- Assumed ROS epoch in file names is nanoseconds (19 digits, from `%ld` of `rcutils_system_time_now`); not verified on target — `verify_on_target.sh` regex accepts 10+ digits.
- `rcutils_logging_format_message` is documented not thread-safe → serialised by `g_formatMutex`; it adds per-call cost on the caller thread, benchmark numbers in the design are for the stock sink only (re-measure on target).
- Cross compiler is gcc 15 with `-Werror` on the library: `std::atomic_load/store` on `shared_ptr` is deprecated in C++20+ (use a mutex-guarded pointer, as done).
- ThreadSanitizer needs `setarch $(uname -m) -R` on this kernel.
- `rclcpp::init` installs rcl's output handler → install the bridge **after** it.
- spdlog's async path keeps `source_loc` pointers; pass static strings.
- `libgtest-dev` and `cppcheck` were installed with `sudo -A apt-get`; `build/` and `dependencies/` are untracked/generated.
- `CPM-Loader-ais` has many pre-existing modified files; only touch files listed in §4.
- Bridge (`Ros2LogBridge.cpp`) cannot be unit-tested on x86 (needs aarch64 `librcutils`); it is only syntax-checked against the ROS headers and cross-built.

## 7. Status
Done: library, wrapper hooks, JobMgr CMake, 16 host tests (pass, TSAN/ASAN clean), cppcheck clean,
cross build OK, requirements + design docs, helper scripts.

Open (see `docs/requirements.md` §7): confirm on A7H4/simulation that (1) the two `--disable-*`
flags are accepted and no ROS per-pid files appear, (2) JobMgr `RCLCPP_*` output lands in
`LpsSaJobMgrApp.log` in the legacy layout (epoch.ms | SEVERITY | full path:line | text), (3) YAML `log_dir`/limits take effect, (4) rotation into `archive/` + CPU (incl. rcutils formatting) under
load, (5) default log dir persistence/capacity. Not yet done: enabling other apps, CI job
definition, an on-target test stage that emits JUnit, optional drop-count health reporting,
adding `log_*` keys to `ros2_config/LpsSaJobMgrApp.yaml`.

## 8. Rules for improving this component
1. Read `docs/requirements.md` and `docs/detailed_design.md` first; update both (and the traceability table) with any behavioural change; keep requirement IDs stable.
2. Any new behaviour gets a host test in `test/` registered via `cpm_add_unit_test`; run `run_host_tests.sh`, then once with `thread`.
3. Re-run the cross build (`build_cross_incremental.sh`) – host success does not prove the A7H4 gcc 15 build.
4. Keep `AppLogging` ROS-free; ROS-specific code stays in `Ros2LogBridge`.
5. Update README config table and this prompt's §7 status when something changes.
6. Do not change the opt-in mechanism (`cpm_logging` link → `CPM_SPDLOG_LOGGING`) without agreeing it with the user.

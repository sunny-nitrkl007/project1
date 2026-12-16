// Micro-benchmark behind the numbers in detailed_design.md section 6.
// Compares: sync file + flush per message (~ROS2 today), sync rotating, async rotating.
//
// Build/run on the host (spdlog/fmt headers from the vendored dependencies):
//   D=<ssp>/dependencies
//   g++ -O2 -std=c++17 -DSPDLOG_FMT_EXTERNAL -DFMT_HEADER_ONLY
//       -isystem $D/spdlog_1.16.0/include -isystem $D/fmt_12.0.0/include
//       bench_logging.cpp -o /tmp/bench_logging -pthread && /tmp/bench_logging
//   (single command line; wrapped here for readability)
// Absolute numbers depend on the machine (page-cache writes are cheap on a host);
// rerun on the A7H4 (cross-compile with the target toolchain) for real figures.
#include <spdlog/async.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <vector>

using Clock = std::chrono::steady_clock;

static void Run(const char* name, const std::shared_ptr<spdlog::logger>& logger, bool flushEach)
{
    constexpr int kMessages = 200000;
    std::vector<long> ns;
    ns.reserve(kMessages);
    char buf[256];

    const auto start = Clock::now();
    for (int i = 0; i < kMessages; ++i) {
        const auto t0 = Clock::now();
        std::snprintf(buf, sizeof buf, "Default AutoStorePassCount is: %d storage root %s", i, "/tmp/x");
        logger->info(buf);
        if (flushEach) {
            logger->flush();
        }
        ns.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
    }
    const double total = std::chrono::duration<double>(Clock::now() - start).count();
    std::sort(ns.begin(), ns.end());
    std::printf("%-36s mean=%6.0fns p50=%6ldns p99=%7ldns p99.9=%8ldns max=%9ldns\n", name,
                total / kMessages * 1e9, ns[kMessages / 2], ns[kMessages * 99 / 100],
                ns[kMessages * 999 / 1000], ns.back());
    logger->flush();
}

int main()
{
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cpm_log_bench";
    fs::remove_all(dir);
    fs::create_directories(dir);
    spdlog::set_pattern("%Y-%m-%d %H:%M:%S.%e | %l | %s:%# | %v");

    Run("sync basic file, flush each (~ROS2)",
        std::make_shared<spdlog::logger>(
            "a", std::make_shared<spdlog::sinks::basic_file_sink_mt>((dir / "sync.log").string(), true)),
        true);

    Run("sync rotating, no flush",
        std::make_shared<spdlog::logger>(
            "b", std::make_shared<spdlog::sinks::rotating_file_sink_mt>((dir / "rot.log").string(),
                                                                         5 * 1024 * 1024, 5)),
        false);

    auto pool = std::make_shared<spdlog::details::thread_pool>(8192, 1);
    Run("async rotating, overrun_oldest",
        std::make_shared<spdlog::async_logger>(
            "c", std::make_shared<spdlog::sinks::rotating_file_sink_mt>((dir / "async.log").string(),
                                                                         5 * 1024 * 1024, 5),
            pool, spdlog::async_overflow_policy::overrun_oldest),
        false);

    fs::remove_all(dir);
    return 0;
}

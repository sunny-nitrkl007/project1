#include "AppLogging.hpp"

#include "ArchivingFileSink.hpp"

#include <spdlog/async.h>
#include <spdlog/details/thread_pool.h>
#include <spdlog/sinks/stdout_sinks.h>
#include <spdlog/spdlog.h>

#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <ctime>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <vector>

namespace cpm::logging
{

namespace
{

constexpr std::chrono::seconds kFlushInterval{1};
constexpr std::chrono::seconds kDropReportInterval{60};
constexpr std::size_t kWorkerThreads = 1;

struct Impl
{
    // Declared first so it is destroyed last: queued messages still need the pool.
    std::shared_ptr<spdlog::details::thread_pool> pool;
    std::shared_ptr<spdlog::logger> logger;
    std::string appName;

    std::atomic<std::int64_t> nextDropReportNs{0};
    std::atomic<std::uint64_t> reportedDrops{0};
};

std::mutex g_initMutex;  // serialises Init/Shutdown
std::mutex g_implMutex;  // guards only the g_impl pointer; held for a pointer copy
std::shared_ptr<Impl> g_impl;

std::int64_t SteadyNowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

spdlog::level::level_enum ToSpdlog(Severity s)
{
    switch (s) {
    case Severity::Debug: return spdlog::level::debug;
    case Severity::Info: return spdlog::level::info;
    case Severity::Warn: return spdlog::level::warn;
    case Severity::Error: return spdlog::level::err;
    case Severity::Fatal: return spdlog::level::critical;
    }
    return spdlog::level::err;
}

std::string SanitizeFileName(const std::string& name)
{
    std::string out;
    for (char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '_' || c == '-' || c == '.';
        out += ok ? c : '_';
    }
    return out.empty() ? "app" : out;
}

std::shared_ptr<Impl> Current()
{
    std::lock_guard<std::mutex> lock(g_implMutex);
    return g_impl;
}

std::shared_ptr<Impl> Exchange(std::shared_ptr<Impl> next)
{
    std::lock_guard<std::mutex> lock(g_implMutex);
    g_impl.swap(next);
    return next;
}

void ShutdownLocked()
{
    std::shared_ptr<Impl> old = Exchange(nullptr);
    if (!old) {
        return;
    }
    spdlog::flush_every(std::chrono::seconds(0));
    spdlog::drop(old->appName);
    try {
        old->logger->flush();
    }
    catch (const std::exception&) {
    }
    // Releasing the last reference joins the worker, which drains the queue.
}

void ReportDrops(Impl& impl)
{
    if (!impl.pool) {
        return;
    }
    const std::int64_t now = SteadyNowNs();
    std::int64_t due = impl.nextDropReportNs.load(std::memory_order_relaxed);
    if (now < due ||
        !impl.nextDropReportNs.compare_exchange_strong(
            due, now + std::chrono::duration_cast<std::chrono::nanoseconds>(kDropReportInterval).count())) {
        return;
    }
    const std::uint64_t total = impl.pool->overrun_counter();
    const std::uint64_t seen = impl.reportedDrops.exchange(total);
    if (total > seen) {
        impl.logger->log(spdlog::level::warn,
                         "logging queue overflow: {} message(s) dropped ({} total)",
                         total - seen,
                         total);
    }
}

} // namespace

bool AppLogging::Init(const LogConfig& config)
{
    std::lock_guard<std::mutex> lock(g_initMutex);
    ShutdownLocked();

    const std::string appName = SanitizeFileName(config.appName);
    bool fileOk = true;

    std::vector<spdlog::sink_ptr> sinks;
    try {
        std::filesystem::create_directories(config.logDir);
        sinks.push_back(std::make_shared<ArchivingFileSinkMt>(
            config.logDir, appName, config.maxSizeBytes, config.maxFiles));
    }
    catch (const std::exception& e) {
        fileOk = false;
        std::fprintf(stderr, "AppLogging: cannot open log file in '%s': %s; logging to stderr only\n",
                     config.logDir.c_str(), e.what());
    }
    if (config.console || !fileOk) {
        sinks.push_back(std::make_shared<spdlog::sinks::stderr_sink_mt>());
    }

    auto impl = std::make_shared<Impl>();
    impl->appName = appName;
    try {
        if (config.async) {
            impl->pool = std::make_shared<spdlog::details::thread_pool>(config.queueSize, kWorkerThreads);
            impl->logger = std::make_shared<spdlog::async_logger>(
                appName, sinks.begin(), sinks.end(), impl->pool,
                spdlog::async_overflow_policy::overrun_oldest);
        }
        else {
            impl->logger = std::make_shared<spdlog::logger>(appName, sinks.begin(), sinks.end());
        }
    }
    catch (const std::exception& e) {
        std::fprintf(stderr, "AppLogging: logger creation failed: %s\n", e.what());
        return false;
    }

    // Severity filtering is already done by rcutils before the handler runs.
    impl->logger->set_level(spdlog::level::trace);
    impl->logger->set_pattern(config.pattern);
    impl->logger->flush_on(spdlog::level::err);
    impl->nextDropReportNs = SteadyNowNs() +
        std::chrono::duration_cast<std::chrono::nanoseconds>(kDropReportInterval).count();

    spdlog::drop(appName);
    spdlog::register_logger(impl->logger);
    spdlog::flush_every(kFlushInterval);

    // Own timestamp: the raw pattern prints the message only.
    char started[32];
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    ::localtime_r(&now, &tm);
    std::strftime(started, sizeof(started), "%Y-%m-%d %H:%M:%S", &tm);
    impl->logger->log(spdlog::source_loc{__FILE__, __LINE__, __func__}, spdlog::level::info,
                      "=== {} logging started {} (pid {}, max {} bytes x {} files, {}) ===",
                      appName, started, static_cast<long>(::getpid()), config.maxSizeBytes,
                      config.maxFiles + 1, config.async ? "async" : "sync");

    Exchange(impl);
    return fileOk;
}

void AppLogging::Shutdown()
{
    std::lock_guard<std::mutex> lock(g_initMutex);
    ShutdownLocked();
}

bool AppLogging::IsInitialized()
{
    return static_cast<bool>(Current());
}

void AppLogging::Log(Severity severity,
                     const char* loggerName,
                     const char* file,
                     int line,
                     const char* function,
                     std::chrono::system_clock::time_point timestamp,
                     const std::string& message)
{
    std::shared_ptr<Impl> impl = Current();
    if (!impl) {
        return;
    }
    try {
        const spdlog::source_loc loc{file ? file : "", line, function ? function : ""};
        if (loggerName && *loggerName != '\0' && impl->appName != loggerName) {
            std::string tagged;
            tagged.reserve(message.size() + 2 + std::char_traits<char>::length(loggerName) + 1);
            tagged.append("[").append(loggerName).append("] ").append(message);
            impl->logger->log(timestamp, loc, ToSpdlog(severity), tagged);
        }
        else {
            impl->logger->log(timestamp, loc, ToSpdlog(severity), message);
        }
        ReportDrops(*impl);
    }
    catch (const std::exception&) {
        // Logging must never take the application down.
    }
}

void AppLogging::Flush()
{
    if (auto impl = Current()) {
        try {
            impl->logger->flush();
        }
        catch (const std::exception&) {
        }
    }
}

std::uint64_t AppLogging::DroppedMessages()
{
    auto impl = Current();
    return (impl && impl->pool) ? impl->pool->overrun_counter() : 0;
}

} // namespace cpm::logging

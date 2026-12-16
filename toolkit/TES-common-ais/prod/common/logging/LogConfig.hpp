#pragma once

#include <cstddef>
#include <cstdlib>
#include <string>

namespace cpm::logging
{

// Standalone default: human-readable date, spdlog level names.
inline constexpr char kDefaultPattern[] = "%Y-%m-%d %H:%M:%S.%e | %l | %s:%# | %v";
// For callers that deliver complete, already formatted lines (the ROS bridge).
inline constexpr char kRawPattern[] = "%v";

// Runtime configuration of the application logger.
// Defaults can be overridden by environment variables (FromEnvironment) and
// afterwards by ROS parameters (see ApplyNodeParameters in Ros2LogBridge.hpp).
struct LogConfig
{
    // Live file <logDir>/<appName>_<pid>_<epoch_ns>.log (+ symlink <appName>.log); closed files
    // move to <logDir>/archive/.
    std::string appName = "app";
    std::string logDir = "/tmp/appdata/CPM/log";

    std::size_t maxSizeBytes = 5u * 1024u * 1024u;  // per file
    std::size_t maxFiles = 1;                       // archived files kept in archive/

    bool console = true;  // also write to stderr
    bool async = true;    // file I/O off the calling thread

    std::size_t queueSize = 8192;  // async queue entries; oldest dropped on overflow

    std::string pattern = kDefaultPattern;  // spdlog pattern, see kRawPattern

    static LogConfig FromEnvironment(const std::string& appName)
    {
        LogConfig cfg;
        cfg.appName = appName;

        if (const char* v = std::getenv("CPM_LOG_DIR")) {
            if (*v != '\0') {
                cfg.logDir = v;
            }
        }
        if (const char* v = std::getenv("CPM_LOG_MAX_SIZE_MB")) {
            const long mb = std::strtol(v, nullptr, 10);
            if (mb > 0) {
                cfg.maxSizeBytes = static_cast<std::size_t>(mb) * 1024u * 1024u;
            }
        }
        if (const char* v = std::getenv("CPM_LOG_MAX_FILES")) {
            const long n = std::strtol(v, nullptr, 10);
            if (n >= 0) {
                cfg.maxFiles = static_cast<std::size_t>(n);
            }
        }
        if (const char* v = std::getenv("CPM_LOG_CONSOLE")) {
            cfg.console = (std::string(v) != "0");
        }
        if (const char* v = std::getenv("CPM_LOG_ASYNC")) {
            cfg.async = (std::string(v) != "0");
        }
        return cfg;
    }

    bool operator==(const LogConfig& o) const
    {
        return appName == o.appName && logDir == o.logDir && maxSizeBytes == o.maxSizeBytes &&
               maxFiles == o.maxFiles && console == o.console && async == o.async &&
               queueSize == o.queueSize && pattern == o.pattern;
    }
    bool operator!=(const LogConfig& o) const { return !(*this == o); }
};

} // namespace cpm::logging

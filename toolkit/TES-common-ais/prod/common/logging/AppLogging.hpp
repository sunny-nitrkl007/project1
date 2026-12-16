#pragma once

#include <chrono>
#include <cstdint>
#include <string>

#include "LogConfig.hpp"

namespace cpm::logging
{

enum class Severity
{
    Debug,
    Info,
    Warn,
    Error,
    Fatal
};

// spdlog-backed application logger: size-based rotating file sink, optional
// stderr sink, optional async queue. ROS-independent; the RCLCPP_* macros are
// connected to it by Ros2LogBridge.
class AppLogging
{
public:
    // Creates (or re-creates) the logger. Safe to call again with a new config;
    // pending messages of the previous logger are flushed first. Returns false
    // if the log directory/file could not be opened; the logger then falls back
    // to stderr only so messages are never lost silently.
    static bool Init(const LogConfig& config);

    // Flushes pending messages and releases the logger. Idempotent.
    static void Shutdown();

    static bool IsInitialized();

    // `file` and `function` must stay valid for the program lifetime
    // (__FILE__ / __func__), as spdlog's async path keeps only the pointers.
    static void Log(Severity severity,
                    const char* loggerName,
                    const char* file,
                    int line,
                    const char* function,
                    std::chrono::system_clock::time_point timestamp,
                    const std::string& message);

    static void Flush();

    // Messages discarded because the async queue overflowed since Init().
    static std::uint64_t DroppedMessages();
};

} // namespace cpm::logging

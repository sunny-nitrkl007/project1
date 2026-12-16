#include "Ros2LogBridge.hpp"

#include <rcutils/logging.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>

namespace cpm::logging
{

namespace
{

std::atomic<rcutils_logging_output_handler_t> g_previousHandler{nullptr};

// rcutils_logging_format_message() is documented as not thread-safe.
std::mutex g_formatMutex;

// Formats with the same routine and format string rcutils uses for the console
// ({date_time_with_ms} | {severity} | {file_name}:{line_number} | {message}), so lines
// are identical to the existing ROS2 output. Returns false if formatting fails.
bool FormatLikeRcutils(const rcutils_log_location_t* location,
                       int severity,
                       const char* name,
                       rcutils_time_point_value_t timestamp,
                       const char* message,
                       std::string& line)
{
    rcutils_allocator_t allocator = rcutils_get_default_allocator();
    rcutils_char_array_t buffer = rcutils_get_zero_initialized_char_array();
    if (rcutils_char_array_init(&buffer, 1024, &allocator) != RCUTILS_RET_OK) {
        return false;
    }
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(g_formatMutex);
        ok = rcutils_logging_format_message(location, severity, name, timestamp, message, &buffer) ==
             RCUTILS_RET_OK;
    }
    if (ok) {
        line.assign(buffer.buffer);
    }
    if (rcutils_char_array_fini(&buffer) != RCUTILS_RET_OK) {
        ok = false;
    }
    return ok;
}

Severity ToSeverity(int rcutilsSeverity)
{
    if (rcutilsSeverity >= RCUTILS_LOG_SEVERITY_FATAL) {
        return Severity::Fatal;
    }
    if (rcutilsSeverity >= RCUTILS_LOG_SEVERITY_ERROR) {
        return Severity::Error;
    }
    if (rcutilsSeverity >= RCUTILS_LOG_SEVERITY_WARN) {
        return Severity::Warn;
    }
    if (rcutilsSeverity >= RCUTILS_LOG_SEVERITY_INFO) {
        return Severity::Info;
    }
    return Severity::Debug;
}

void OutputHandler(const rcutils_log_location_t* location,
                   int severity,
                   const char* name,
                   rcutils_time_point_value_t timestamp,
                   const char* format,
                   va_list* args)
{
    if (!AppLogging::IsInitialized()) {
        if (auto prev = g_previousHandler.load()) {
            prev(location, severity, name, timestamp, format, args);
        }
        return;
    }

    char stackBuf[1024];
    va_list argsCopy;
    va_copy(argsCopy, *args);
    const int needed = std::vsnprintf(stackBuf, sizeof(stackBuf), format, argsCopy);
    va_end(argsCopy);

    std::string message;
    if (needed < 0) {
        message = format;
    }
    else if (static_cast<std::size_t>(needed) < sizeof(stackBuf)) {
        message.assign(stackBuf, static_cast<std::size_t>(needed));
    }
    else {
        message.resize(static_cast<std::size_t>(needed) + 1);
        va_copy(argsCopy, *args);
        std::vsnprintf(message.data(), message.size(), format, argsCopy);
        va_end(argsCopy);
        message.resize(static_cast<std::size_t>(needed));
    }

    std::string line;
    if (!FormatLikeRcutils(location, severity, name, timestamp, message.c_str(), line)) {
        line = std::move(message);  // never lose the text if rcutils formatting fails
    }

    const auto when = std::chrono::system_clock::time_point(
        std::chrono::duration_cast<std::chrono::system_clock::duration>(std::chrono::nanoseconds(timestamp)));

    // Empty logger name: the line is already complete (see MakeRos2LogConfig).
    AppLogging::Log(ToSeverity(severity), "",
                    location ? location->file_name : "",
                    location ? static_cast<int>(location->line_number) : 0,
                    location ? location->function_name : "",
                    when, line);
}

} // namespace

LogConfig MakeRos2LogConfig(const std::string& appName)
{
    LogConfig cfg = LogConfig::FromEnvironment(appName);
    cfg.pattern = kRawPattern;
    return cfg;
}

char* const* Ros2LogInitArgs(int& count)
{
    static char ros[] = "--ros-args";
    static char noExternal[] = "--disable-external-lib-logs";
    static char noRosout[] = "--disable-rosout-logs";
    static char* const args[] = {ros, noExternal, noRosout, nullptr};
    count = 3;
    return args;
}

void InstallRos2LogBridge()
{
    rcutils_logging_output_handler_t current = rcutils_logging_get_output_handler();
    if (current != &OutputHandler) {
        g_previousHandler.store(current);
        rcutils_logging_set_output_handler(&OutputHandler);
    }
}

void UninstallRos2LogBridge()
{
    if (rcutils_logging_get_output_handler() == &OutputHandler) {
        if (auto prev = g_previousHandler.load()) {
            rcutils_logging_set_output_handler(prev);
        }
    }
}

void ApplyNodeParameters(rclcpp::Node& node, LogConfig& config)
{
    auto declareOnce = [&node](const std::string& name, const rclcpp::ParameterValue& dflt) {
        if (!node.has_parameter(name)) {
            node.declare_parameter(name, dflt);
        }
    };

    declareOnce("log_dir", rclcpp::ParameterValue(config.logDir));
    declareOnce("log_max_size_mb",
                rclcpp::ParameterValue(static_cast<int>(config.maxSizeBytes / (1024u * 1024u))));
    declareOnce("log_max_files", rclcpp::ParameterValue(static_cast<int>(config.maxFiles)));
    declareOnce("log_console", rclcpp::ParameterValue(config.console));
    declareOnce("log_async", rclcpp::ParameterValue(config.async));

    LogConfig updated = config;
    const std::string dir = node.get_parameter("log_dir").as_string();
    if (!dir.empty()) {
        updated.logDir = dir;
    }

    const int sizeMb = static_cast<int>(node.get_parameter("log_max_size_mb").as_int());
    if (sizeMb > 0) {
        updated.maxSizeBytes = static_cast<std::size_t>(sizeMb) * 1024u * 1024u;
    }
    const int files = static_cast<int>(node.get_parameter("log_max_files").as_int());
    if (files >= 0) {
        updated.maxFiles = static_cast<std::size_t>(files);
    }
    updated.console = node.get_parameter("log_console").as_bool();
    updated.async = node.get_parameter("log_async").as_bool();

    if (updated != config) {
        config = updated;
        AppLogging::Init(config);
    }
}

} // namespace cpm::logging

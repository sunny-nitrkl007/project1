#pragma once

#include <rclcpp/rclcpp.hpp>

#include "AppLogging.hpp"
#include "LogConfig.hpp"

namespace cpm::logging
{

// Config for ROS apps: environment defaults plus the raw pattern, because the bridge
// delivers complete lines formatted by rcutils (RCUTILS_CONSOLE_OUTPUT_FORMAT), so the
// log file lines are identical to the existing ROS2 console/file lines.
LogConfig MakeRos2LogConfig(const std::string& appName);

// Arguments to append to the rclcpp::init() argv (after argv[0]) so that ROS2
// stops creating its own un-rotated log files and /rosout publishers.
// Returned pointers are static and null-terminated.
char* const* Ros2LogInitArgs(int& count);

// Redirects every RCLCPP_* / RCUTILS_LOG_* message to AppLogging.
// Must be called after rclcpp::init(), which installs rcl's own handler.
// Messages logged while AppLogging is not initialised fall through to the
// previously installed handler.
void InstallRos2LogBridge();

// Restores the handler that was active before InstallRos2LogBridge().
void UninstallRos2LogBridge();

// Reads log_dir, log_max_size_mb, log_max_files, log_console and log_async from
// the node's parameters (declaring them with the current values as defaults)
// and re-initialises AppLogging if any value differs. `config` is updated.
void ApplyNodeParameters(rclcpp::Node& node, LogConfig& config);

} // namespace cpm::logging

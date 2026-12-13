///////////////////////////////////////////////////////////////////////////////
/// @file    MachSerialNumApp.cpp
/// @brief   See MachSerialNumApp.h.
///
/// @attention COPYRIGHT (C) 2026 CATERPILLAR INC. ALL RIGHTS RESERVED.
///////////////////////////////////////////////////////////////////////////////
#include "MachSerialNumApp.h"

#include <cmath>

#include "ros2wrapper/ROS2Logger.hpp"

using mach_serial_num::ConfigFileWriter;

namespace
{

// Reliable + volatile mirrors AIS SCS delivery: nothing is lost while both
// sides run, and a restarted subscriber does not replay a stale MSN.
rclcpp::QoS machineSnQos()
{
    return rclcpp::QoS(rclcpp::KeepLast(10)).reliable().durability_volatile();
}

} // namespace

MachSerialNumApp::MachSerialNumApp(const std::string& taskName) :
    ros2_wrapper::Ros2TaskWrapper(taskName),
    cycleRateHz_(10.0)
{
}

MachSerialNumApp::~MachSerialNumApp() = default;

bool MachSerialNumApp::initialize()
{
    declare_parameter<std::string>("logger_threshold", "warn");
    ROS2Logger::Instance().SetLogLevel(get_parameter("logger_threshold").as_string());

    declare_parameter<double>("cycle_rate_hz", 10.0);
    cycleRateHz_ = get_parameter("cycle_rate_hz").as_double();
    if (!std::isfinite(cycleRateHz_) || cycleRateHz_ <= 0.0) {
        RCLCPP_FATAL(get_logger(), "cycle_rate_hz must be a positive number");
        return false;
    }

    declare_parameter<std::string>("etc_dir", "");
    declare_parameter<std::string>("machine_sn_topic", "machine_sn");
    declare_parameter<std::string>("machine_variant_topic", "machine_variant");
    declare_parameter<bool>("enable_machine_variant", true);

    const auto etcDir = mach_serial_num::resolveEtcDirectory(get_parameter("etc_dir").as_string());
    if (etcDir.empty()) {
        RCLCPP_FATAL(get_logger(), "No etc directory: set etc_dir, APP_ETC_DIR or HOME");
        return false;
    }
    RCLCPP_INFO(get_logger(), "Using etc directory %s", etcDir.c_str());

    robotWriter_ = std::make_unique<ConfigFileWriter>(etcDir, mach_serial_num::RobotFileName);
    machineSnRosIn_ = std::make_unique<ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::MachineSN>>(
            shared_from_this(), get_parameter("machine_sn_topic").as_string(), machineSnQos());

    if (get_parameter("enable_machine_variant").as_bool()) {
        variantWriter_ = std::make_unique<ConfigFileWriter>(etcDir, mach_serial_num::VariantFileName);
        optionsWriter_ = std::make_unique<ConfigFileWriter>(etcDir, mach_serial_num::OptionsFileName);
        machineVariantRosIn_ = std::make_unique<ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::MachineVariant>>(
                shared_from_this(), get_parameter("machine_variant_topic").as_string(), machineSnQos());
    }

    return true;
}

void MachSerialNumApp::startExecutiveTimer()
{
    createExecutiveTimer(cycleRateHz_);
}

bool MachSerialNumApp::executive()
{
    processMachineSn();
    processMachineVariant();
    return true;
}

void MachSerialNumApp::processMachineSn()
{
    if (!machineSnRosIn_ || !robotWriter_) {
        return;
    }

    cpm_common_interfaces::msg::MachineSN msg;
    while (machineSnRosIn_->get(msg)) {
        if (msg.machine_sn_status != SclBlkSigStatusValid) {
            RCLCPP_DEBUG(get_logger(), "MSN status is invalid, ignoring");
            continue;
        }

        // Only the first 8 characters are stored, as in AIS setMSN().
        const std::string msn = mach_serial_num::truncateMsn(msg.machine_sn);
        if (!mach_serial_num::isValidMsn(msn)) {
            RCLCPP_ERROR(get_logger(), "Not updating msn to %s because it is invalid", msn.c_str());
            continue;
        }

        const std::string previous = robotWriter_->current();
        logResult(*robotWriter_, robotWriter_->update(msn), previous);
    }
}

void MachSerialNumApp::processMachineVariant()
{
    if (!machineVariantRosIn_ || !variantWriter_ || !optionsWriter_) {
        return;
    }

    cpm_common_interfaces::msg::MachineVariant msg;
    while (machineVariantRosIn_->get(msg)) {
        if (msg.machine_variant_status == SclBlkSigStatusValid) {
            const std::string previous = variantWriter_->current();
            logResult(*variantWriter_, variantWriter_->update(msg.machine_variant), previous);
        }
        if (msg.machine_options_status == SclBlkSigStatusValid) {
            const std::string previous = optionsWriter_->current();
            logResult(*optionsWriter_, optionsWriter_->update(msg.machine_options), previous);
        }
    }
}

void MachSerialNumApp::logResult(const ConfigFileWriter& writer, ConfigFileWriter::Result result,
                                 const std::string& previous)
{
    const std::string path = writer.filePath().string();
    switch (result) {
    case ConfigFileWriter::Result::Unchanged:
        RCLCPP_DEBUG(get_logger(), "%s unchanged (\"%s\")", path.c_str(), writer.current().c_str());
        break;
    case ConfigFileWriter::Result::Written:
        RCLCPP_WARN(get_logger(), "Updated %s from \"%s\" to \"%s\"",
                    path.c_str(), previous.c_str(), writer.current().c_str());
        break;
    case ConfigFileWriter::Result::Locked:
        RCLCPP_ERROR(get_logger(), "%s found, %s will NOT be updated to \"%s\"",
                     writer.lockFilePath().c_str(), path.c_str(), writer.current().c_str());
        break;
    case ConfigFileWriter::Result::WriteFailed:
        RCLCPP_ERROR(get_logger(), "Failed to update %s: %s", path.c_str(), writer.lastError().c_str());
        break;
    }
}

void MachSerialNumApp::cleanup()
{
    RCLCPP_INFO(get_logger(), "MachSerialNumApp cleanup");
    executiveTimer_.reset();

    // An MSN change is followed ~1 s later by a system restart; write anything
    // already received so WeighApp/JobMgr see the new robot file in their own cleanup.
    processMachineSn();
    processMachineVariant();

    machineVariantRosIn_.reset();
    machineSnRosIn_.reset();
}

int main(int argc, char** argv)
{
    return ros2_wrapper::Ros2TaskWrapper::run<MachSerialNumApp>(argc, argv, "MachSerialNumApp");
}

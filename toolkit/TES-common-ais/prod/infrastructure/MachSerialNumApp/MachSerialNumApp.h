///////////////////////////////////////////////////////////////////////////////
/// @file    MachSerialNumApp.h
/// @brief   ROS2 replacement for the AIS MachSerialNumTask. Receives the
///          machine serial number (and optionally the machine variant and
///          options) and keeps the robot/variant/options files in the etc
///          directory up to date. No AIS dependency.
///
/// @attention COPYRIGHT (C) 2026 CATERPILLAR INC. ALL RIGHTS RESERVED.
///////////////////////////////////////////////////////////////////////////////
#ifndef MACH_SERIAL_NUM_APP_H
#define MACH_SERIAL_NUM_APP_H

#include <memory>
#include <string>

#include <cpm_common_interfaces/msg/machine_sn.hpp>
#include <cpm_common_interfaces/msg/machine_variant.hpp>

#include "ros2wrapper/Ros2TaskWrapper.h"
#include "ros2wrapper/RosInputInterface.h"

#include "ConfigFileWriter.h"

class MachSerialNumApp : public ros2_wrapper::Ros2TaskWrapper
{
public:
    explicit MachSerialNumApp(const std::string& taskName);
    ~MachSerialNumApp() override;

    bool initialize() override;
    bool executive() override;
    void cleanup() override;
    void startExecutiveTimer() override;

private:
    /// SCLBlkSig::is_status_valid() equivalent.
    static constexpr uint8_t SclBlkSigStatusValid = 0;

    void processMachineSn();
    void processMachineVariant();
    void logResult(const mach_serial_num::ConfigFileWriter& writer,
                   mach_serial_num::ConfigFileWriter::Result result,
                   const std::string& previous);

    double cycleRateHz_;

    std::unique_ptr<mach_serial_num::ConfigFileWriter> robotWriter_;
    std::unique_ptr<mach_serial_num::ConfigFileWriter> variantWriter_;
    std::unique_ptr<mach_serial_num::ConfigFileWriter> optionsWriter_;

    std::unique_ptr<ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::MachineSN>> machineSnRosIn_;
    std::unique_ptr<ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::MachineVariant>> machineVariantRosIn_;
};

#endif // MACH_SERIAL_NUM_APP_H

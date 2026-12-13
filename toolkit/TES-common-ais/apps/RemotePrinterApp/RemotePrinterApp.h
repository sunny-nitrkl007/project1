#ifndef REMOTEPRINTERAPP_H
#define REMOTEPRINTERAPP_H

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include <cpm_common_interfaces/msg/file_transfer_bridge_request.hpp>
#include <cpm_common_interfaces/msg/serial_printer_request.hpp>

#include "ros2wrapper/Ros2TaskWrapper.h"
#include "ros2wrapper/RosInputInterface.h"
#include "ros2wrapper/RosOutputInterface.h"

#include "RemotePrinterSerialRequest.h"
#include "RemotePrinterFileTransferRequest.h"

class RemotePrinterApp: public ros2_wrapper::Ros2TaskWrapper
{
public:
    explicit RemotePrinterApp(const std::string& taskName);
    virtual ~RemotePrinterApp();

    bool initialize() override;
    bool executive() override;
    void cleanup() override;
    void startExecutiveTimer() override;

protected:
    bool print(const std::string& str, uint8_t numberOfCopies = 1);

    static constexpr auto NEW_LINE = '\n';
    static constexpr auto FORM_FEED = '\f'; // Form Feed

private:
    uint32_t destinationFid_;

    std::unique_ptr<ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::SerialPrinterRequest>>
        requestInputChannel_;
    std::unique_ptr<ros2_wrapper::RosOutputInterface<cpm_common_interfaces::msg::FileTransferBridgeRequest>>
        fileTransferBridgeRequestOutput_;

    std::filesystem::path tempRoot_;
};

#endif

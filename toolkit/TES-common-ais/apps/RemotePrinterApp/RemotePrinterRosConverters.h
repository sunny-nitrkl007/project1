#ifndef REMOTEPRINTERROSCONVERTERS_H
#define REMOTEPRINTERROSCONVERTERS_H

#include <cpm_common_interfaces/msg/file_transfer_bridge_request.hpp>
#include <cpm_common_interfaces/msg/serial_printer_request.hpp>

#include "RemotePrinterFileTransferRequest.h"
#include "RemotePrinterSerialRequest.h"

namespace remoteprinter_conv {

remoteprinter_data::SerialPrinterRequest convertSerialPrinterRequestFromRos(
    const cpm_common_interfaces::msg::SerialPrinterRequest& msg);

cpm_common_interfaces::msg::FileTransferBridgeRequest convertFileTransferBridgeRequestToRos(
    const remoteprinter_data::FileTransferBridgeRequest& request);

}  // namespace remoteprinter_conv

#endif  // REMOTEPRINTERROSCONVERTERS_H

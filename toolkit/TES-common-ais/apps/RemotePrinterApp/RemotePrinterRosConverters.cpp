#include "RemotePrinterRosConverters.h"

namespace remoteprinter_conv {

// SerialPrinterRequest msg -> app-local request: command, file_path (arg1) and number_of_copies (arg2) are copied;
// the "at most 3 copies" limit stays in SerialPrinterRequest::numberOfCopies().
remoteprinter_data::SerialPrinterRequest convertSerialPrinterRequestFromRos(
    const cpm_common_interfaces::msg::SerialPrinterRequest& msg) {
    remoteprinter_data::SerialPrinterRequest request;
    request.command = static_cast<remoteprinter_data::SerialPrinterRequestCommand>(msg.command);
    request.arg1 = msg.file_path;
    request.arg2 = msg.number_of_copies;
    return request;
}

// app-local FileTransferBridgeRequest -> msg: all six fileAttr fields are copied.
cpm_common_interfaces::msg::FileTransferBridgeRequest convertFileTransferBridgeRequestToRos(
    const remoteprinter_data::FileTransferBridgeRequest& request) {
    cpm_common_interfaces::msg::FileTransferBridgeRequest msg;
    msg.telematics_file_number = request.fileAttr.TelematicsFileNumber;
    msg.size_in_bytes = request.fileAttr.SizeInBytes;
    msg.name = request.fileAttr.Name;
    msg.dir_path = request.fileAttr.DirPath;
    msg.fid_source = request.fileAttr.FidSource;
    msg.fid_destination = request.fileAttr.FidDestination;
    return msg;
}

}  // namespace remoteprinter_conv

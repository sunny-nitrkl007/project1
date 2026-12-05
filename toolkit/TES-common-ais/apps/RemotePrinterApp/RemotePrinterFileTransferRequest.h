#ifndef REMOTEPRINTERFILETRANSFERREQUEST_H
#define REMOTEPRINTERFILETRANSFERREQUEST_H

#include <cstdint>
#include <string>

namespace remoteprinter_data {

// App-local copy of the file transfer request (AIS: FileTransferBridgeRequest, interfaces/FileTransferBridgeRequest).
struct FileTransferBridgeRequest {
    using FileType_t = uint32_t;
    enum class FileType : FileType_t {
        CPMTicket = 10688,
        PRODUCTIVITY_REPORT = 10129,
        CONFIG_FILE_STATUS = 10087,
        ANALYSIS_MODULE_APPLICATION_LOG = 10496,
        TMAC_CYCLE = 10354,
        TMAC_LOAD = 10355,
        TMAC_DIPPER = 10356,
        TMAC_MODE = 10357,
        TMAC_TKPH = 10446,
        TMAC_TKPH_ENABLE = 10447,
        TMAC_PCS_CYCLE = 10358,
        PAYLOAD_TRUCK_LIST = 10242,
        PAYLOAD_MATERIAL_LIST = 10245,
        PAYLOAD_PRINTER = 10425,
        // For backwards compatibility with CPM
        VP3 = PRODUCTIVITY_REPORT,
        TPMS_CYCLE = TMAC_CYCLE,
        TPMS_LOAD = TMAC_LOAD,
        TPMS_DIPPER = TMAC_DIPPER,
        TPMS_MODE = TMAC_MODE,
        TPMS_TKPH = TMAC_TKPH,
        PCS_CYCLE = TMAC_PCS_CYCLE,
        PRINT = PAYLOAD_PRINTER
    };

    struct FileAttr {
        uint32_t TelematicsFileNumber{0};  // File Type
        uint32_t SizeInBytes{0};
        std::string Name;
        std::string DirPath;
        uint32_t FidSource{0};
        uint32_t FidDestination{0};
    };

    FileAttr fileAttr;
};

}  // namespace remoteprinter_data

#endif  // REMOTEPRINTERFILETRANSFERREQUEST_H

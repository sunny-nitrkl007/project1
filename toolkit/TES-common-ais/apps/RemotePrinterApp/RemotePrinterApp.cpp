#include <string>
#include <iostream>
#include <fstream>
#include <sstream>

#include <fileio/iflocker.hpp>

#include "RemotePrinterSerialRequest.h"
#include "RemotePrinterFileTransferRequest.h"

#include "Payload/Payload.pb.h"

#include "RemotePrinterApp.h"
#include "ROS2Logger.hpp"
#include "RemotePrinterRosConverters.h"
#include <cmath>

namespace fs = std::filesystem;

constexpr auto DEFAULT_TEMP_ROOT = (R"(/tmp/RemotePrinterApp/temp)");

static constexpr auto TEST_STRING = R"(  @@@@@@@         @@@    @@@@@@@@@@@@
 @@@@@@@@@       @@@@@   @@@@@@@@@@@@
@@@@@@@@@@@      @@@@@   @@@@@@@@@@@@
@@@@@ @@@@@      @@@@@   @@@@@@@@@@@@
@@@@   @@@@     @@@@@@@     @@@@@
@@@@   @@@@     @@@@@@@     @@@@@
@@@@   @@@@    @@@@@@@@@    @@@@@
@@@@   @@@@    @@@@ @@@@    @@@@@
@@@@   @@@@    @@@   @@@    @@@@@
@@@@   @@@@   @@@@   @@@@   @@@@@
@@@@          @@@@@@@@@@@   @@@@@
@@@@          @@@@@@@@@@@   @@@@@
@@@@          @@@@@ @@@@@   @@@@@
@@@@         @@@@@   @@@@@  @@@@@
@@@@   @@@@  @@@@  :  @@@@  @@@@@
@@@@   @@@@  @@@  :::  @@@  @@@@@
@@@@   @@@@  @@ .:::::. @@  @@@@@
@@@@   @@@@  @ .:::::::. @  @@@@@
@@@@   @@@@   .:::::::::.   @@@@@
@@@@   @@@@  :::::::::::::  @@@@@
@@@@@ @@@@  :::::::::::::::  @@@@
@@@@@@@@@ .:::::::::::::::::. @@@
 @@@@@@@ .:::::::::::::::::::. @@
  @@@@@ ::::::::::::::::::::::: @)";


/*
 * Constructor
 */
RemotePrinterApp::RemotePrinterApp(const std::string& taskName) :
    ros2_wrapper::Ros2TaskWrapper(taskName),
    destinationFid_(0),
    tempRoot_(DEFAULT_TEMP_ROOT) {
}


/*
 * Destructor
 */
RemotePrinterApp::~RemotePrinterApp() {
}


/*
 * ROS2 node initialization
 */
bool RemotePrinterApp::initialize() {
    bool everythingOk = true;

    { // AIS loggerThreshold mapped to the five ROS2Logger levels; an unknown value keeps the default level.
        const auto threshold = declare_parameter<std::string>("logger_threshold", "error");
        ROS2Logger::Instance().SetLogLevel(threshold);
        if (threshold == "emerg") ROS2Logger::Instance().SetLogLevel("fatal");
        if (threshold == "alert" || threshold == "crit") ROS2Logger::Instance().SetLogLevel("error");
        if (threshold == "notice") ROS2Logger::Instance().SetLogLevel("info");
    }


    RCLCPP_INFO(ROS2Logger::Instance().GetLogger(), "RemotePrinterApp::initialize");

    { // scheduler/schedulerPriority are inherited from commonTaskParams.rb (ECM-dependent): derived from autonomy_ecm.
        const bool autonomy = declare_parameter<bool>("autonomy_ecm", false);
        const auto scheduler = declare_parameter<std::string>("scheduler", autonomy ? "SCHED_RR" : "SCHED_OTHER");
        int64_t priority = declare_parameter<int64_t>("scheduler_priority", autonomy ? 1 : 0);
        if (scheduler == "SCHED_OTHER") priority = 0;
        if ((scheduler != "SCHED_RR" && scheduler != "SCHED_FIFO" && scheduler != "SCHED_OTHER") ||
            (scheduler != "SCHED_OTHER" && (priority < 1 || priority > 99))) {
            RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(), "Invalid scheduler parameters");
        }
        else if (!applyRealtimeScheduling(scheduler, static_cast<int>(priority))) {
            RCLCPP_WARN(ROS2Logger::Instance().GetLogger(), "Continuing without real-time scheduling.");
        }
    }

    // This will abort the program if there is a problem.
    GOOGLE_PROTOBUF_VERIFY_VERSION;

    { // Get the parameters and print them out.
        // Get Destination FID
        destinationFid_ = static_cast<uint32_t>(declare_parameter<int64_t>("destination_fid", 0));

        RCLCPP_INFO(ROS2Logger::Instance().GetLogger(), "Destination Fid '%d'", destinationFid_);

        { // Get temp directory
            tempRoot_ = declare_parameter<std::string>("temp_root", DEFAULT_TEMP_ROOT);

            RCLCPP_INFO(ROS2Logger::Instance().GetLogger(), "Temp root '%s'", tempRoot_.c_str());
        }
    }

    // Bind the print request input interface.
    auto rosNode = shared_from_this();

    // EVENT/COMMAND channel: depth = AIS queueSize 2, same QoS as the bridge writer (CH-QOS-MATCH-PEER).
    requestInputChannel_ =
        std::make_unique<ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::SerialPrinterRequest>>(
            rosNode, "serial_printer_request", rclcpp::QoS(rclcpp::KeepLast(2)).reliable().durability_volatile());

    // Bind the file transfer bridge request output interface; QoS of the other publisher VP3FileCreationApp.
    fileTransferBridgeRequestOutput_ =
        std::make_unique<ros2_wrapper::RosOutputInterface<cpm_common_interfaces::msg::FileTransferBridgeRequest>>(
            rosNode, "file_transfer_bridge_request", rclcpp::QoS(20).reliable().durability_volatile());

    // Create temp directory
    try {
        fs::create_directories(tempRoot_);
    }
    catch (const fs::filesystem_error& e) {
        RCLCPP_ERROR_STREAM(ROS2Logger::Instance().GetLogger(), e.what());
        everythingOk = false;
    }

    return everythingOk;
}


/*
 * ROS2 node executive (timer callback)
 */
bool RemotePrinterApp::executive() {
    RCLCPP_DEBUG(ROS2Logger::Instance().GetLogger(), "RemotePrinterApp::executive");

    // Handle one request at a time
    cpm_common_interfaces::msg::SerialPrinterRequest requestMsg;

    if (requestInputChannel_ && requestInputChannel_->get(requestMsg)) {
        const remoteprinter_data::SerialPrinterRequest request =
            remoteprinter_conv::convertSerialPrinterRequestFromRos(requestMsg);
        switch (request.command) {
            case (remoteprinter_data::SerialPrinterRequestCommand::PRINT): {
                tes_common_ais::IFlocker ifl(request.filePath());
                if (ifl) {
                    std::ifstream& ifs = ifl.ifstream();

                    std::ostringstream oss;
                    oss << ifs.rdbuf();

                    // If the last character is not a new line, add it.
                    if (NEW_LINE != ifs.seekg(-1, std::ios_base::end).get()) {
                        oss << NEW_LINE;
                    }

                    // Add the form feed to give some space for the next copy
                    oss << FORM_FEED;

                    print(oss.str(), request.numberOfCopies());

                    ifl.close();
                }
                else {
                    RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),
                                 "Cannot open and lock print request file for reading.");
                }
                break;
            }
            case (remoteprinter_data::SerialPrinterRequestCommand::TEST): {
                std::ostringstream oss;
                oss << TEST_STRING << NEW_LINE << FORM_FEED;
                print(oss.str(), request.numberOfCopies());
                break;
            }
            default: {
                RCLCPP_WARN(ROS2Logger::Instance().GetLogger(), "Unsupported command.");
                break;
            }
        }
    }

    return true;
}


/*
 * Print a string
 */
bool RemotePrinterApp::print(const std::string& str, uint8_t numberOfCopies) {

    RCLCPP_INFO(ROS2Logger::Instance().GetLogger(), "Printing %d copies.", numberOfCopies);

    if (str.empty() || (numberOfCopies == 0)) {
        return true;
    }

    bool success = false;

    // Create the message
    Cat::Payload::PrinterReport printMessage;
    printMessage.set_number_of_copies(numberOfCopies);
    printMessage.set_raw_text(str);

    // Create file name
    std::string fileName;
    {
        std::stringstream ss;
        ss << static_cast<unsigned int>(remoteprinter_data::FileTransferBridgeRequest::FileType::PRINT) << ".prt";
        fileName = ss.str();
    }

    // Create file path
    fs::path filePath = tempRoot_ / fileName;

    std::size_t bytesWritten = 0;

    { // Open the file and write it
        std::ofstream ofs(filePath.string(), std::ios_base::out | std::ios_base::binary | std::ios_base::trunc);
        if (ofs) {
            if (printMessage.SerializeToOstream(&ofs)) {
                bytesWritten = ofs.tellp();
            }
            ofs.close();
        }
    }

    // Fill out the request to file transfer bridge
    if (bytesWritten > 0) {
        if (nullptr != fileTransferBridgeRequestOutput_) {
            remoteprinter_data::FileTransferBridgeRequest request;
            request.fileAttr.Name = fileName;
            request.fileAttr.TelematicsFileNumber =
                static_cast<uint32_t>(remoteprinter_data::FileTransferBridgeRequest::FileType::PRINT);
            request.fileAttr.DirPath = filePath.parent_path().string() + "/";
            request.fileAttr.SizeInBytes = bytesWritten;
            request.fileAttr.FidDestination = destinationFid_;

            if (fileTransferBridgeRequestOutput_->publish(
                    remoteprinter_conv::convertFileTransferBridgeRequestToRos(request))) {
                RCLCPP_INFO(ROS2Logger::Instance().GetLogger(), "Published print request to file transfer bridge.");
                success = true;
            }
            else {
                RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),
                             "Failed to publish print request to file transfer bridge.");
            }
        }
        else {
            RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),
                     "Cannot publish print request to file transfer bridge, no output interface.");
        }
    }
    else {
        RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(), "Failed to write to the file for the print request.");
    }

    return success;
}


void RemotePrinterApp::startExecutiveTimer() {
    constexpr double kAisCycleRateHz = 2.0;
    double cycleRateHz = declare_parameter<double>("cycle_rate_hz", kAisCycleRateHz);
    if (!std::isfinite(cycleRateHz) || cycleRateHz <= 0.0) {
        RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(), "Invalid cycle_rate_hz %f, using %f Hz", cycleRateHz,
                     kAisCycleRateHz);
        cycleRateHz = kAisCycleRateHz;
    }
    createExecutiveTimer(cycleRateHz);
}

/*
 * ROS2 node cleanup
 */
void RemotePrinterApp::cleanup() {
    RCLCPP_INFO(ROS2Logger::Instance().GetLogger(), "RemotePrinterApp::cleanup");
    executiveTimer_.reset();
    requestInputChannel_.reset();
    fileTransferBridgeRequestOutput_.reset();
}

int main(int argc, char** argv)
{
    return ros2_wrapper::Ros2TaskWrapper::run<RemotePrinterApp>(argc, argv);
}

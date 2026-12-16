/*******************************************************************************
** COPYRIGHT (C) 2016-2017 CATERPILLAR INC. ALL RIGHTS RESERVED.
--------------------------------------------------------------------------------
FILE NAME: LpsSaJobMgrApp.cpp
DESCRIPTION:
*******************************************************************************/
/*******************************************************************************
** -- #Include's --
*******************************************************************************/
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <pthread.h>
#include <sched.h>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/archive/binary_oarchive.hpp>
#include <boost/archive/binary_iarchive.hpp>
#include <boost/property_tree/ptree.hpp>
#include <boost/property_tree/json_parser.hpp>
#include "ros2wrapper/ROS2Logger.hpp"
#include <fileio/sha1_fstream.hpp>
#include <scl_prmsw.h>
#include <lps_sea_defs.h>

#include "LpsSaJobMgrApp.h"
#include "JobMgrLegacyLoadRecord.h"

namespace fs = boost::filesystem;

namespace {
bool checkSEAEnableStatus(const uint16_t& status) {
    bool seaEnabled = false;

    switch(status)
    {
    case SCL_PRMSW_FEAT_STATUS_INSTALLED_ENABLED:
    case SCL_PRMSW_FEAT_STATUS_FREE_USE_INSTALLED:
        seaEnabled = true;
        break;
    case SCL_PRMSW_FEAT_STATUS_UNINSTALLED:
    case SCL_PRMSW_FEAT_STATUS_INSTALLED_DISABLED:
    case SCL_PRMSW_FEAT_STATUS_NONE:
    default:
        seaEnabled = false;
        break;
    }

    return seaEnabled;
}
}

// This is the file that all of the tasks are stored in.
// A "task" is basically an in process load record.
#define TASKS_FILENAME_BIN (R"(Tasks.bin)")

// This is where the load record used to be stored before multi-task was supported.
// We read from this file and put it in task #1, then delete this file.
#define LOAD_RECORD_FILENAME_BIN (R"(LoadRecord.bin)")

#define CONFIG_FILENAME_BIN (R"(JobMgrCnfg.bin)")

#define STATS_FILENAME_BIN (R"(JobMgrStats.bin)")

#define SIMPLE_CAL_FILENAME_BIN (R"(JobMgrSimpleCal.bin)")

#define DEFAULT_STORAGE_ROOT (R"(/tmp/LpsSaJobMgrApp/storage)")

/*******************************************************************************
** -- Data Declarations --
*******************************************************************************/
// parseLegacyInstanceName() and the ROS2Logger::SetFeatureName() call now
// live in Ros2TaskWrapper::run() (base class), shared across apps.

/******************************************************************************
FUNCTION NAME:LpsSaJobMgrApp::LpsSaJobMgrApp()
DESCRIPTION:
PARAMETER DESCRIPTION:
RETURN VALUE:
*******************************************************************************/
LpsSaJobMgrApp::LpsSaJobMgrApp(const std::string& taskName):
    ros2_wrapper::Ros2TaskWrapper(taskName), LpsJobMgrJobTrackerInfoTbl(),
    LpsSaJobMgrTxRosOut_(nullptr), LpsSaJobMgrReqstIn(nullptr), LpsSaJobMgrDebugRosOut_(nullptr), LpsSaJobMgrRespChannelOutput_(nullptr),
    weighAppTxDataReceived_(false), weighAppInf_(),
    weighReqstOut_(nullptr), weighRespIn_(nullptr), weighTxIn_(nullptr),
    LpsSaSwitchInput(nullptr), LpsSaOutputChannelRosOut_(nullptr), AisJhm2TxInput(nullptr), displayStateInputRos_(nullptr),
    ShmClockInputRos(nullptr), dataLinkDataInputRos_(nullptr), loadRecordOutputChannel_(nullptr),
    tasks_(), config_(), stats_(), simpleCal_(), storageRoot_(DEFAULT_STORAGE_ROOT), defaultTargetWeight_(0.0),
    machineMSN(), storeRejectedExpireTime(std::chrono::steady_clock::time_point::min()),
    autonomyConditionDiagnosticsTxInputRos_(nullptr),
    SEALevel1EssentialsInstalled_(true), SEALevel2ProInstalled_(true), SEALegalForTradeInstalled_(false),
    eddtInputRos_(nullptr), totalWeightAccuracy_(LPS_WEIGH_BUCKET_WEIGHT_ACCURACY_NONE)
{
}
/******************************************************************************
FUNCTION NAME:LpsSaJobMgrApp::~LpsSaJobMgrApp( )
DESCRIPTION:
PARAMETER DESCRIPTION:
RETURN VALUE:
*******************************************************************************/
LpsSaJobMgrApp::~LpsSaJobMgrApp( )
{
    cleanupRosInterfaces();
}

void LpsSaJobMgrApp::cleanupRosInterfaces()
{
    weighAppInf_.stop();
    delete weighReqstOut_;
    weighReqstOut_ = nullptr;
    delete weighRespIn_;
    weighRespIn_ = nullptr;
    delete weighTxIn_;
    weighTxIn_ = nullptr;

    delete LpsSaJobMgrTxRosOut_;
    LpsSaJobMgrTxRosOut_ = nullptr;
    delete LpsSaJobMgrReqstIn;
    LpsSaJobMgrReqstIn = nullptr;
    delete LpsSaJobMgrDebugRosOut_;
    LpsSaJobMgrDebugRosOut_ = nullptr;
    delete LpsSaJobMgrRespChannelOutput_;
    LpsSaJobMgrRespChannelOutput_ = nullptr;
    delete LpsSaSwitchInput;
    LpsSaSwitchInput = nullptr;
    delete LpsSaOutputChannelRosOut_;
    LpsSaOutputChannelRosOut_ = nullptr;
    delete AisJhm2TxInput;
    AisJhm2TxInput = nullptr;
    delete displayStateInputRos_;
    displayStateInputRos_ = nullptr;
    delete ShmClockInputRos;
    ShmClockInputRos = nullptr;
    delete dataLinkDataInputRos_;
    dataLinkDataInputRos_ = nullptr;
    delete loadRecordOutputChannel_;
    loadRecordOutputChannel_ = nullptr;
    delete autonomyConditionDiagnosticsTxInputRos_;
    autonomyConditionDiagnosticsTxInputRos_ = nullptr;
    delete eddtInputRos_;
    eddtInputRos_ = nullptr;
}
/******************************************************************************
FUNCTION NAME:LpsSaJobMgrApp::initialize
DESCRIPTION:
PARAMETER DESCRIPTION:
RETURN VALUE:bool
*******************************************************************************/
bool LpsSaJobMgrApp::initialize( )
{
    bool everythingOk = true;
    LpsSaJobMgrCnfg defaultConfig;
    
    {
        declare_parameter<std::string>("logger_threshold", "error");
        std::string const loggerThreshold = get_parameter("logger_threshold").as_string();
        ROS2Logger::Instance().SetLogLevel(loggerThreshold);
    }

    { // Default matches config/LpsSaJobMgrApp.rb: "scheduler" => "SCHED_RR", "schedulerPriority" => 1.
        declare_parameter<std::string>("scheduler", "SCHED_RR");
        declare_parameter<int>("scheduler_priority", 1);
        std::string schedulerPolicy = get_parameter("scheduler").as_string();
        int schedulerPriority = static_cast<int>(get_parameter("scheduler_priority").as_int());
        if (!applyRealtimeScheduling(schedulerPolicy, schedulerPriority)) {
            RCLCPP_WARN(get_logger(), "Continuing without real-time scheduling.");
        }
    }

    { // Get the configs.
        declare_parameter<std::string>("storage_root", DEFAULT_STORAGE_ROOT);
        declare_parameter<int>("simple_cal_max_trucks_supported", 0);
        declare_parameter<bool>("horn_store_enable", false);
        declare_parameter<int>("auto_store_pass_count_default", LPSSAJOBMGRCNFG_AUTO_STORE_PASS_COUNT_DEFAULT);
        declare_parameter<std::string>("internal_msn", machineMSN);
        declare_parameter<std::string>("ui_show_feature_config_json_file_path", "");
        declare_parameter<bool>("rosbag.enabled", false);
        declare_parameter<std::vector<std::string>>(
            "rosbag.record_topics", std::vector<std::string>{});
        declare_parameter<std::vector<std::string>>(
            "rosbag.output_record_topics", std::vector<std::string>{});
        declare_parameter<std::string>("rosbag.storage_id", "mcap");
        declare_parameter<std::string>("rosbag.output_dir", "");
        declare_parameter<bool>("rosbag_playback_enabled", false);
        declare_parameter<std::string>("rosbag_playback_path", "");
        // Default preserves existing configurations that enable all six outputs.
        declare_parameter<std::vector<std::string>>("rosbag.playback_topics", {
            "lps_sa_job_mgr_tx_channel",
            "lps_sa_job_mgr_debug_channel",
            "lps_sa_job_mgr_resp_channel",
            "output_channel",
            "lps_sa_weigh_reqst_channel",
            "lps_sa_load_record_channel"});

        storageRoot_ = get_parameter("storage_root").as_string();
        rosbagRecordEnabled = get_parameter("rosbag.enabled").as_bool();
        rosbagRecordTopics = get_parameter("rosbag.record_topics").as_string_array();
        rosbagOutputRecordTopics = get_parameter("rosbag.output_record_topics").as_string_array();
        rosbagStorageId = get_parameter("rosbag.storage_id").as_string();
        rosbagRecordPath = get_parameter("rosbag.output_dir").as_string();
        rosbagPlaybackEnabled = get_parameter("rosbag_playback_enabled").as_bool();
        rosbagPlaybackPath = get_parameter("rosbag_playback_path").as_string();
        rosbagPlaybackTopics = get_parameter("rosbag.playback_topics").as_string_array();
        if (rosbagRecordEnabled && rosbagRecordPath.empty())
        {
            RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),
                         "ROS 2 bag recording is enabled but rosbag.output_dir is empty");
            rosbagRecordEnabled = false;
        }
        if (rosbagRecordEnabled && rosbagRecordTopics.empty() && rosbagOutputRecordTopics.empty())
        {
            RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),
                         "ROS 2 bag recording is enabled but no input or output topics are selected");
            rosbagRecordEnabled = false;
        }
        if (rosbagRecordEnabled && rosbagStorageId.empty())
        {
            RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),
                         "ROS 2 bag recording is enabled but rosbag.storage_id is empty");
            rosbagRecordEnabled = false;
        }
        if (rosbagPlaybackEnabled && rosbagPlaybackPath.empty())
        {
            RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),
                         "ROS 2 bag playback is enabled but rosbag_playback_path is empty");
            rosbagPlaybackEnabled = false;
        }

        for (std::string& topicName : rosbagRecordTopics)
        {
            while (!topicName.empty() && topicName.front() == '/')
            {
                topicName.erase(topicName.begin());
            }
        }

        for (std::string& topicName : rosbagPlaybackTopics)
        {
            while (!topicName.empty() && topicName.front() == '/')
            {
                topicName.erase(topicName.begin());
            }
        }

        for (std::string& topicName : rosbagOutputRecordTopics)
        {
            while (!topicName.empty() && topicName.front() == '/')
            {
                topicName.erase(topicName.begin());
            }
        }

        const std::vector<std::string> supportedPlaybackTopics = {
            "lps_sa_job_mgr_tx_channel",
            "lps_sa_job_mgr_debug_channel",
            "lps_sa_job_mgr_resp_channel",
            "output_channel",
            "lps_sa_weigh_reqst_channel",
            "lps_sa_load_record_channel"};
        for (const std::string& topicName : rosbagPlaybackTopics)
        {
            if (std::find(supportedPlaybackTopics.begin(), supportedPlaybackTopics.end(), topicName) ==
                supportedPlaybackTopics.end())
            {
                RCLCPP_WARN(get_logger(), "Unsupported ROS 2 bag playback topic '%s'; ignoring it",
                            topicName.c_str());
            }
        }
        for (const std::string& topicName : rosbagOutputRecordTopics)
        {
            if (std::find(supportedPlaybackTopics.begin(), supportedPlaybackTopics.end(), topicName) ==
                supportedPlaybackTopics.end())
            {
                RCLCPP_WARN(get_logger(), "Unsupported ROS 2 bag output recording topic '%s'; ignoring it",
                            topicName.c_str());
            }
        }

        const std::vector<std::string> supportedRecordTopics = {
            "lps_sa_job_mgr_reqst_channel",
            "switch_input_scs",
            "ais_jhm2_tx_channel",
            "lps_sa_ui_display_state_interface",
            "shm_clock_input",
            "data_link_data",
            "autonomy_condition_diagnostics_tx_channel",
            "event_diagnostic_data",
            "lps_sa_weigh_resp_channel",
            "lps_sa_weigh_tx_channel"};

        for (const std::string& topicName : rosbagRecordTopics)
        {
            if (std::find(supportedRecordTopics.begin(), supportedRecordTopics.end(), topicName) ==
                supportedRecordTopics.end())
            {
                RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),
                             "Unsupported ROS 2 bag recording topic in rosbag.record_topics: '%s'",
                             topicName.c_str());
            }
        }


        { // Default Horn Store Enable
            defaultConfig.hornStoreEnable = get_parameter("horn_store_enable").as_bool();
           RCLCPP_INFO(ROS2Logger::Instance().GetLogger(),"Default HornStoreEnable is: %d", defaultConfig.hornStoreEnable);
        }

        { // Simple Cal Max Trucks
            int simpleCalMaxTrucksSupported = get_parameter("simple_cal_max_trucks_supported").as_int();
            if (simpleCalMaxTrucksSupported > 0) {
                // Got max simple cal trucks from config
                simpleCal_.setMaxQueueSize(static_cast<uint_least32_t>(simpleCalMaxTrucksSupported));
            }
        }

        { // Default Auto Store Pass Count
            defaultConfig.autoStorePassCount = LPSSAJOBMGRCNFG_AUTO_STORE_PASS_COUNT_DEFAULT;
            int autoStorePassCount = get_parameter("auto_store_pass_count_default").as_int();
            if (autoStorePassCount > LPSSAJOBMGRCNFG_AUTO_STORE_PASS_COUNT_MAX) {
                autoStorePassCount = LPSSAJOBMGRCNFG_AUTO_STORE_PASS_COUNT_MAX;
            }
            else if (autoStorePassCount < LPSSAJOBMGRCNFG_AUTO_STORE_PASS_COUNT_MIN) {
                autoStorePassCount = LPSSAJOBMGRCNFG_AUTO_STORE_PASS_COUNT_MIN;
            }

            defaultConfig.autoStorePassCount = static_cast<uint16_t>(autoStorePassCount);
           RCLCPP_INFO(ROS2Logger::Instance().GetLogger(),"Default AutoStorePassCount is: %d", defaultConfig.autoStorePassCount);
        }

        { // MSN
            machineMSN = get_parameter("internal_msn").as_string();
        }

       RCLCPP_INFO(ROS2Logger::Instance().GetLogger(),"Storage Root: %s", storageRoot_.c_str());
    }

    /* Initialize time information. */
    serviceHourMeter_ = 0;
    tzInfo_.offset = 0;
    tzInfo_.index = -1;

    auto rosNode = shared_from_this();

    /* Helpers for topic-specific ROS 2 bag paths and configured playback. */
    // Generate a topic-specific bag path using the configured root directory.
    // Example:
    //   "/opt/appdata/CPM/LpsSaJobMgrApp/rosbags/recordings" + "switch_input_scs"
    //   -> "/opt/appdata/CPM/LpsSaJobMgrApp/rosbags/recordings/switch_input_scs"
    const auto topicBagPath = [](const std::string& basePath, const std::string& topicName)
    {
        if (basePath.empty())
        {
            return std::string();
        }

        std::string path = basePath;

        if (path.back() != '/' && path.back() != '\\')
        {
            path += '/';
        }
        return path + topicName;
    };

    //Check whether the given topic is selected for recording
    const auto isRecordTopicSelected = [this](const std::string& topicName)
    {
        std::string normalizedTopicName = topicName;
        while (!normalizedTopicName.empty() && normalizedTopicName.front() == '/')
        {
            normalizedTopicName.erase(normalizedTopicName.begin());
        }
        return std::find(rosbagRecordTopics.begin(), rosbagRecordTopics.end(), normalizedTopicName) !=
               rosbagRecordTopics.end();
    };

    //Generate a safe, topic-specific folder name for recording
    const auto recordFolderForTopic = [&isRecordTopicSelected](const std::string& topicName)
    {
        if (!isRecordTopicSelected(topicName)) return std::string();
        std::string folderName = topicName;
        while (!folderName.empty() && folderName.front() == '/')
        {
            folderName.erase(folderName.begin());
        }
        std::replace(folderName.begin(), folderName.end(), '/', '_');
        return folderName;
    };

    //Enable or disable recording through YAML and generate the recording path for selected topics
    const auto recordBagPathForTopic = [this, &recordFolderForTopic, &topicBagPath](
        const std::string& topicName) -> std::string
    {
        std::string bagPath;
        if (rosbagRecordEnabled)
        {
            std::string folder = recordFolderForTopic(topicName);
                if(!folder.empty()){
                    bagPath = topicBagPath(rosbagRecordPath, folder);
                }
                else{
                     RCLCPP_INFO(ROS2Logger::Instance().GetLogger(),
                        "ROS2 bag recording not selected for topic '%s'",topicName.c_str());
                    }
        }
        else{
            RCLCPP_INFO(ROS2Logger::Instance().GetLogger(),
                "ROS2 bag recording is disabled. Continuing normal operation.");
        }
        return bagPath;
    };

    // Start ROS2 bag playback for the specified output topic when
    // playback is enabled through configuration. Validates that the
    // recorded bag exists before starting playback
    const auto startPlaybackForTopic = [this, &topicBagPath](auto* output, const std::string& topicName)
    {
        if (rosbagPlaybackEnabled)
        {
            if (!output) return;
            if (std::find(rosbagPlaybackTopics.begin(), rosbagPlaybackTopics.end(), topicName) ==
                rosbagPlaybackTopics.end()) return;
            const std::string bagPath = topicBagPath(rosbagPlaybackPath, topicName);

            boost::system::error_code ec;
            if (!fs::exists(bagPath, ec))
            {
                RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),
                            "ROS 2 playback bag does not exist for topic '%s': '%s'",
                            topicName.c_str(),
                            bagPath.c_str());
            }
            else if(!output->StartPlayback(bagPath))
            {
                RCLCPP_WARN(
                    ROS2Logger::Instance().GetLogger(),"Failed to start ROS2 bag playback for topic '%s'. ""Continuing normal operation.",
                    topicName.c_str());
            }
        }
        else
        {
            RCLCPP_INFO(ROS2Logger::Instance().GetLogger(),
            "ROS2 bag playback is disabled for topic '%s'.",
            topicName.c_str());
        }
    };

    // Ensure the configured recording root exists before opening topic bags.
    if (rosbagRecordEnabled)
    {
        boost::system::error_code ec;
        fs::create_directories(rosbagRecordPath, ec);
        if (!ec)
        {
            const fs::path session = fs::path(rosbagRecordPath) / fs::unique_path("session-%%%%-%%%%-%%%%-%%%%", ec);
            if (!ec && fs::create_directory(session, ec))
            {
                rosbagRecordPath = session.string();
                RCLCPP_WARN(get_logger(), "ROS 2 recording session: %s", rosbagRecordPath.c_str());
            }
            else if (!ec)
                ec = boost::system::errc::make_error_code(boost::system::errc::file_exists);
        }
        if (ec)
        {
            RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),
                         "Cannot create ROS2 bag output directory '%s': %s",
                         rosbagRecordPath.c_str(), ec.message().c_str());
            rosbagRecordEnabled = false;
        }
    }

    /* Initialsing SCS interface*/
    LpsSaJobMgrTxRosOut_ = new ros2_wrapper::RosOutputInterface<job_mgr_interfaces::msg::LpsSaJobMgrTxChannel>(rosNode, "lps_sa_job_mgr_tx_channel");
    LpsSaJobMgrDebugRosOut_ = new ros2_wrapper::RosOutputInterface<job_mgr_interfaces::msg::LpsSaJobMgrDebugChannel>(rosNode, "lps_sa_job_mgr_debug_channel");
    LpsSaJobMgrRespChannelOutput_ = new ros2_wrapper::RosOutputInterface<job_mgr_interfaces::msg::LpsSaJobMgrRespChannel>(rosNode, "lps_sa_job_mgr_resp_channel");
    LpsSaOutputChannelRosOut_ = new ros2_wrapper::RosOutputInterface<job_mgr_interfaces::msg::OutputChannel>(rosNode, "output_channel");

    if(rosbagRecordEnabled){
        LpsSaJobMgrReqstIn = new ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::LpsSaJobMgrReqstChannel>(rosNode, "lps_sa_job_mgr_reqst_channel", recordBagPathForTopic("lps_sa_job_mgr_reqst_channel"), rosbagStorageId);
        LpsSaSwitchInput = new ros2_wrapper::RosInputInterface<job_mgr_interfaces::msg::SwitchInputScs>(rosNode, "switch_input_scs", recordBagPathForTopic("switch_input_scs"), rosbagStorageId);
        AisJhm2TxInput = new ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::AisJhm2TxChannel>(rosNode, "ais_jhm2_tx_channel", recordBagPathForTopic("ais_jhm2_tx_channel"), rosbagStorageId);
        displayStateInputRos_ = new ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::LpsSaUIDisplayStateInterface>(
                rosNode, "lps_sa_ui_display_state_interface", recordBagPathForTopic("lps_sa_ui_display_state_interface"), rosbagStorageId);
            ShmClockInputRos = new ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::ShmClockInput>(rosNode, "shm_clock_input", recordBagPathForTopic("shm_clock_input"), rosbagStorageId);
            dataLinkDataInputRos_ = new ros2_wrapper::RosInputInterface<job_mgr_interfaces::msg::DataLinkData>(rosNode, "data_link_data", recordBagPathForTopic("data_link_data"), rosbagStorageId);
        autonomyConditionDiagnosticsTxInputRos_ = new ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::AutonomyConditionDiagnosticsTxChannel>(
                rosNode, "autonomy_condition_diagnostics_tx_channel", recordBagPathForTopic("autonomy_condition_diagnostics_tx_channel"), rosbagStorageId);
            eddtInputRos_ = new ros2_wrapper::RosInputInterface<job_mgr_interfaces::msg::EventDiagnosticData>(rosNode, "event_diagnostic_data", recordBagPathForTopic("event_diagnostic_data"), rosbagStorageId);
    }
    else{
        LpsSaJobMgrReqstIn = new ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::LpsSaJobMgrReqstChannel>(rosNode, "lps_sa_job_mgr_reqst_channel");
        LpsSaSwitchInput = new ros2_wrapper::RosInputInterface<job_mgr_interfaces::msg::SwitchInputScs>(rosNode, "switch_input_scs");
        AisJhm2TxInput = new ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::AisJhm2TxChannel>(rosNode, "ais_jhm2_tx_channel");
        displayStateInputRos_ = new ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::LpsSaUIDisplayStateInterface>(
                rosNode, "lps_sa_ui_display_state_interface");
        ShmClockInputRos = new ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::ShmClockInput>(rosNode, "shm_clock_input");
        dataLinkDataInputRos_ = new ros2_wrapper::RosInputInterface<job_mgr_interfaces::msg::DataLinkData>(rosNode, "data_link_data");
        autonomyConditionDiagnosticsTxInputRos_ = new ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::AutonomyConditionDiagnosticsTxChannel>(
                rosNode, "autonomy_condition_diagnostics_tx_channel");
        eddtInputRos_ = new ros2_wrapper::RosInputInterface<job_mgr_interfaces::msg::EventDiagnosticData>(rosNode, "event_diagnostic_data");
    }


    if ( !ShmClockInputRos )
    {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(), "\n  ShmClockInput ROS2 interface not configured." );
    }

    if ( !LpsSaJobMgrTxRosOut_ )
    {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(), "\n  LpsSaJobMgrTx ROS2 interface not configured." );
    }

    if ( !LpsSaJobMgrDebugRosOut_ )
    {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(), "\n  LpsSaJobMgrDebug ROS2 interface not configured." );
    }

    if (!LpsSaJobMgrRespChannelOutput_) {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"LpsSaJobMgrRespChannel ROS2 output not initialized");
    }

    if (!LpsSaJobMgrReqstIn) {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"LpsSaJobMgrReqstChannel ROS2 input not initialized");
    }

    if ( !LpsSaSwitchInput )
    {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(), "\n LpsSaSwitchInput Interface  not configured." );
    }

    if ( !LpsSaOutputChannelRosOut_ )
    {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(), "\n OutputChannel ROS2 interface not configured." );
    }

    if (!AisJhm2TxInput) {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"AisJhm2TxChannel ROS2 input not initialized");
    }

    if (!displayStateInputRos_) {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"DisplayStateInput ROS2 input not initialized");
        everythingOk = false;
    }

    if (nullptr == dataLinkDataInputRos_) {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"DataLinkData ROS2 input not initialized.");
        everythingOk = false;
    }

    if (nullptr == autonomyConditionDiagnosticsTxInputRos_) {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"AutonomyConditionDiagnosticsTx ROS2 input not initialized.");
        everythingOk = false;
    }

    { // Initialize the WeighApp interface
        ros2_wrapper::RosOutputInterface<cpm_common_interfaces::msg::LpsSaWeighReqstChannel>* requestOutput =
            new ros2_wrapper::RosOutputInterface<cpm_common_interfaces::msg::LpsSaWeighReqstChannel>(rosNode, "lps_sa_weigh_reqst_channel");
        ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::LpsSaWeighRespChannel>* responseInput =
            new ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::LpsSaWeighRespChannel>(rosNode, "lps_sa_weigh_resp_channel", recordBagPathForTopic("lps_sa_weigh_resp_channel"), rosbagStorageId);
        ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::LpsSaWeighTxChannel>* txInput =
            new ros2_wrapper::RosInputInterface<cpm_common_interfaces::msg::LpsSaWeighTxChannel>(rosNode, "lps_sa_weigh_tx_channel", recordBagPathForTopic("lps_sa_weigh_tx_channel"), rosbagStorageId);

        if (!weighAppInf_.start(get_name(), requestOutput, responseInput, txInput)) {
           RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"Failed to start weigh app interface.");
            everythingOk = false;
        }

        weighReqstOut_ = requestOutput;
        weighRespIn_ = responseInput;
        weighTxIn_ = txInput;
        weighAppTxDataReceived_ = false;
    }

    // Get the load record output channel (now ROS2-only, bridge forwards to AIS SCS consumers)
    loadRecordOutputChannel_ = new ros2_wrapper::RosOutputInterface<job_mgr_interfaces::msg::LpsSaLoadRecordChannel>(rosNode, "lps_sa_load_record_channel");
    if (nullptr == loadRecordOutputChannel_) {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"\n Load record ROS2 output channel not initialized.");
        everythingOk = false;
    }

    if (nullptr == eddtInputRos_) {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"EventDiagnosticData ROS2 input not initialized.");
        everythingOk = false;
    }

    // Record selected live outputs in the session directory. Playback output is
    // not re-recorded; a missing or failed recording never stops the app.
    const auto startOutputRecording = [this, &topicBagPath](auto* output, const std::string& topicName)
    {
        if (!rosbagRecordEnabled || !output ||
            std::find(rosbagOutputRecordTopics.begin(), rosbagOutputRecordTopics.end(), topicName) ==
                rosbagOutputRecordTopics.end()) return;
        if (!output->StartRecording(topicBagPath(rosbagRecordPath, topicName), rosbagStorageId))
        {
            RCLCPP_WARN(get_logger(), "Failed to start output recording for '%s'; continuing normally",
                        topicName.c_str());
        }
    };
    startOutputRecording(LpsSaJobMgrTxRosOut_, "lps_sa_job_mgr_tx_channel");
    startOutputRecording(LpsSaJobMgrDebugRosOut_, "lps_sa_job_mgr_debug_channel");
    startOutputRecording(LpsSaJobMgrRespChannelOutput_, "lps_sa_job_mgr_resp_channel");
    startOutputRecording(LpsSaOutputChannelRosOut_, "output_channel");
    startOutputRecording(weighReqstOut_, "lps_sa_weigh_reqst_channel");
    startOutputRecording(loadRecordOutputChannel_, "lps_sa_load_record_channel");

    // Initialize ROS2 bag playback for selected output interfaces

    if (rosbagPlaybackEnabled)
    {
        startPlaybackForTopic(LpsSaJobMgrTxRosOut_,"lps_sa_job_mgr_tx_channel");
        startPlaybackForTopic(LpsSaJobMgrDebugRosOut_,"lps_sa_job_mgr_debug_channel");
        startPlaybackForTopic(LpsSaJobMgrRespChannelOutput_,"lps_sa_job_mgr_resp_channel");
        startPlaybackForTopic(LpsSaOutputChannelRosOut_,"output_channel");
        startPlaybackForTopic(weighReqstOut_,"lps_sa_weigh_reqst_channel");
        startPlaybackForTopic(loadRecordOutputChannel_,"lps_sa_load_record_channel");
    }

    // Initialize tasks
    tasks_.setDefaultTargetWeight(defaultTargetWeight_);

    // Load stuff from storage
    try {
        fs::create_directories(TEMP_STORAGE_ROOT);
        fs::create_directories(storageRoot_);
    } catch (const fs::filesystem_error& e) {
        RCLCPP_WARN_STREAM(ROS2Logger::Instance().GetLogger(),
            "Failed to create storage_root " << storageRoot_ << ": " << e.what()
            << "; falling back to " << TEMP_STORAGE_ROOT);
        storageRoot_ = TEMP_STORAGE_ROOT;
        try {
            fs::create_directories(storageRoot_);
        } catch (const fs::filesystem_error& e2) {
            RCLCPP_ERROR_STREAM(ROS2Logger::Instance().GetLogger(),
                "Failed to create fallback storage_root " << storageRoot_ << ": " << e2.what());
            everythingOk = false;
        }
    }

    stats_.setFilePath(storageRoot_ / STATS_FILENAME_BIN);
    simpleCal_.setFilePath(storageRoot_ / SIMPLE_CAL_FILENAME_BIN);
    tasks_.setFilePath(makeStoragePath(TASKS_FILENAME_BIN));

    if (everythingOk) {
        try {
            if (!tasks_.load()) {
                jobmgr_data::LpsSaLoadRecordChannelStorage loadRecord;
                if (loadOldLoadRecord(loadRecord)) {
                    // Initialize from existing load record.
                    tasks_.currentTaskLoadInit(loadRecord);
                    tasks_.save();
                }
            }

            if (!config_.load(makeStoragePath(CONFIG_FILENAME_BIN))) {
                config_ = defaultConfig;
            }

            // Load statistics from file.
            stats_.load();

            // Load simple cal data from file.
            simpleCal_.load();
        }
        catch (const fs::filesystem_error& e) {
           RCLCPP_ERROR_STREAM(ROS2Logger::Instance().GetLogger(),e.what());
            everythingOk = false;
        }

    }

    // Delete old load record file that is no longer needed
    try {
        tes_common_ais::sha1_fstream::remove_files(makeStoragePath(LOAD_RECORD_FILENAME_BIN));
    }
    catch (const fs::filesystem_error& e) {
       RCLCPP_ERROR_STREAM(ROS2Logger::Instance().GetLogger(),e.what());
    }

    parseUiConfigurableFeatures();		// check if Tip_Off is disabled via Show/Hide

    LpsSaJobMgrPtInit();

    // if multitask is disabled, reset LFT disable state
    if (!config_.multiTaskEnabled) {
        tasks_.allTasksResetLFTDisableState();
    }

    return everythingOk;
}

/******************************************************************************
FUNCTION:                   parseUiConfigurableFeatures
DESCRIPTION:                move the UI Config JSON file to tempRoot and parse it
PARAMETER DESCRIPTION:
RETURN VALUE:               Boolean  
*******************************************************************************/
bool LpsSaJobMgrApp::parseUiConfigurableFeatures() {
    bool ret = false;

    try {
        std::string uiConfigJsonFilePath = get_parameter("ui_show_feature_config_json_file_path").as_string();
        const std::string configDirToken = "${CAT_CONFIG_DIR}";
        const auto configDirTokenPos = uiConfigJsonFilePath.find(configDirToken);
        if (configDirTokenPos != std::string::npos) {
            const char* configDir = std::getenv("CAT_CONFIG_DIR");
            if (nullptr == configDir) {
                RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(), "CAT_CONFIG_DIR environment variable not set");
                return ret;
            }
            uiConfigJsonFilePath.replace(configDirTokenPos, configDirToken.size(), configDir);
        }
        if (!uiConfigJsonFilePath.empty()) {
                RCLCPP_INFO(ROS2Logger::Instance().GetLogger(),"JSON file found: %s", uiConfigJsonFilePath.c_str());

                // Load JSON
                boost::property_tree::ptree tree;
                boost::property_tree::read_json(uiConfigJsonFilePath, tree);

                // Check if flags are set
                if (false == tree.get<bool>("TipOff.supported"))
                {
                    config_.tipOffMode = TIP_OFF_MODE_PILE;
                    config_.tipOffTriggerType = TIP_OFF_TRIGGER_DISABLED;
                   RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"TipOff Disabled via Show/Hide config file Type:%d  Mode:%d", config_.tipOffTriggerType, config_.tipOffMode);
                }

                ret = true;
        }
        else {
            RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"ui_show_feature_config_json_file_path parameter not set");
        }
    }
    catch (const fs::filesystem_error& e) {
       RCLCPP_ERROR_STREAM(ROS2Logger::Instance().GetLogger(),e.what());
    }
    catch (const std::exception &exception) {
       RCLCPP_ERROR_STREAM(ROS2Logger::Instance().GetLogger(),exception.what());
    }
    catch (...)
    {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"Could not copy JSON.");
    }

    return ret;
}

/******************************************************************************
FUNCTION LpsSaJobMgrApp::executive( )
DESCRIPTION:It will send the parameter to UI App,and send the cmds to Weighing App
            and set the response UI App
PARAMETER DESCRIPTION:
RETURN VALUE:
*******************************************************************************/
bool LpsSaJobMgrApp::executive( )
{
   //logQosProfilesOnce();
   RCLCPP_DEBUG(get_logger(), "Executing JobManager Task");

    if (nullptr != autonomyConditionDiagnosticsTxInputRos_) {
        cpm_common_interfaces::msg::AutonomyConditionDiagnosticsTxChannel txData;
        while (autonomyConditionDiagnosticsTxInputRos_->get(txData)) {
            for (const auto & element : txData.sea_list) {
                if (element.reason_code == LPS_SEA_REASON_CODE_149) {
                    SEALevel1EssentialsInstalled_ = checkSEAEnableStatus(element.status);
                }
                else if (element.reason_code == LPS_SEA_REASON_CODE_245) {
                    SEALevel2ProInstalled_ = checkSEAEnableStatus(element.status);
                }
                else if (element.reason_code == LPS_SEA_LFT_REASON_CODE_312) {
                    SEALegalForTradeInstalled_ = checkSEAEnableStatus(element.status);
                    if (!SEALegalForTradeInstalled_) {
                        // reset LFT to always enabled
                        tasks_.allTasksResetLFTDisableState();
                    }
                }
            }
        }
    }

    boolean ret;
    ret=LpsSaJobMgrScsRx();
    if(SUCCESS != ret)
    {
       RCLCPP_ERROR(get_logger(), "\n Line no = %d,'LpsSaJobMgrUpdate:LpsSaJobMgrScsRx' function return code = %d\n", __LINE__, ret);
    }

    ret = LpsSaJobMgrPtUpdate();

    if(SUCCESS != ret)
    {
       RCLCPP_ERROR(get_logger(), "\n Line no = %d,'LpsSaJobMgrUpdate:LpsSaJobMgrPtUpdate' function return code = %d\n", __LINE__, ret);

        return FAIL;
    }

    /* send the UI Parameter to UI App*/
    ret =LpsSaJobMgrScsTx();
    if(SUCCESS != ret)
    {
       RCLCPP_ERROR(get_logger(), "\n Line no = %d,'LpsSaJobMgrUpdate:LpsSaJobMgrScsTx' function return code = %d\n", __LINE__, ret);

        return FAIL;
    }

    if (nullptr != LpsSaJobMgrDebugRosOut_) {
        job_mgr_interfaces::msg::LpsSaJobMgrDebugChannel txOut;
        txOut.current_state = LpsSaJobMgrWmOutput.pt_current_state;
        txOut.tipoff_assist_activation_count = stats_.tipoffAssistActivationCount;
        LpsSaJobMgrDebugRosOut_->publish(txOut);
    }

    // Save statistics if needed
    stats_.save();

    // Reset simple cal data if we have received data from the weigh app saying that we are not calibrated.
    if ((LPS_WEIGH_SYSTEM_CALIBRATED != LpsJobMgrJobTrackerInfoTbl.CalStat) && (weighAppTxDataReceived_)) {
        if (simpleCal_.queueSize() > 0) {
            simpleCal_.reset();
        }
    }

    // Save simple cal data if needed.
    simpleCal_.save();

    // Return true for the executive method to be periodically invoked
    return true;

}

void LpsSaJobMgrApp::startExecutiveTimer( )
{
    declare_parameter<double>("cycle_rate_hz", 10.0);
    double cycleRateHz = get_parameter("cycle_rate_hz").as_double();
    createExecutiveTimer(cycleRateHz);
}

/******************************************************************************
FUNCTION LpsSaJobMgrApp::cleanup( )
DESCRIPTION:
PARAMETER DESCRIPTION:
RETURN VALUE:
*******************************************************************************/
void LpsSaJobMgrApp::cleanup( ) {
    RCLCPP_INFO(ROS2Logger::Instance().GetLogger(),"LpsSaJobMgrApp::cleanup");
    executiveTimer_.reset();
    cleanupRosInterfaces();

    // Wait for possible write to robot file
    sleep(2);

    // Remove the default config if robot has changed
    std::ifstream machineModelFp("/opt/etc/robot");
    std::string newMachineMSN;

    if(machineModelFp.good()) {
        machineModelFp >> newMachineMSN;
        if ((machineMSN.compare(newMachineMSN) != 0) && !(newMachineMSN == "CAT99999") && !(machineMSN == "CAT99999")) {
            try {
                tes_common_ais::sha1_fstream::remove_files(makeStoragePath(CONFIG_FILENAME_BIN));
            }
            catch (const fs::filesystem_error& e) {
               RCLCPP_ERROR_STREAM(ROS2Logger::Instance().GetLogger(),e.what());
            }

            simpleCal_.reset();
        }
    }
}

bool LpsSaJobMgrApp::loadOldLoadRecord(jobmgr_data::LpsSaLoadRecordChannelStorage& loadRecord) {
    bool success = false;

    tes_common_ais::sha1_ifstream ifs{ true }; // two_copy
    ifs.open(makeStoragePath(LOAD_RECORD_FILENAME_BIN), std::ios_base::in | std::ios_base::binary);
    if (ifs) {
        // Read the file in
        try {
            boost::archive::binary_iarchive ia(ifs);
            jobmgr_data::LegacyLoadRecordEnvelope<jobmgr_data::LpsSaLoadRecordChannelStorage> legacyRecord;
            ia >> legacyRecord;
            loadRecord = legacyRecord;
           RCLCPP_INFO(ROS2Logger::Instance().GetLogger(),"Loaded load record from storage.");
            success = true;
        }
        catch (const boost::archive::archive_exception& e) {
           RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"Could not deserialize load record from storage.");
           RCLCPP_ERROR_STREAM(ROS2Logger::Instance().GetLogger(),e.what());
        }
        catch (const std::exception& e) {
           RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"Could not deserialize load record from storage");
           RCLCPP_ERROR_STREAM(ROS2Logger::Instance().GetLogger(),e.what());
        }
        catch (...) {
           RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"Could not deserialize load record from storage, unexpected error.");
        }

        ifs.close();

        if (ifs.is_corrupt()) {
            if (ifs.fix_it()) {
                RCLCPP_WARN(ROS2Logger::Instance().GetLogger(),"Load record file was corrupt... fixed it.");
            }
            else {
               RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"Load record file was corrupt... could not fix it.");
            }
        }
    }
    else {
       RCLCPP_ERROR(ROS2Logger::Instance().GetLogger(),"Load record could not be opened from storage.");
    }

    if (!success) {
        loadRecord = jobmgr_data::LpsSaLoadRecordChannelStorage();
        loadRecord.getCurrentSubtotal().truckTargetWeightTonnes = defaultTargetWeight_;
    }

    return success;
}

bool LpsSaJobMgrApp::saveConfig() {
    return config_.save(makeStoragePath(CONFIG_FILENAME_BIN));
}

int main(int argc, char** argv)
{
    return ros2_wrapper::Ros2TaskWrapper::run<LpsSaJobMgrApp>(argc, argv);
}

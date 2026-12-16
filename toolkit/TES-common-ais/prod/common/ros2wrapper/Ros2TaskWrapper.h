///////////////////////////////////////////////////////////////////////////////
/// @file Ros2TaskWrapper.h
/// @brief Base class standing in for AIS task::Task's shape now that apps
///        inherit rclcpp::Node directly instead of task::Task. 
///////////////////////////////////////////////////////////////////////////////

#ifndef _Ros2TaskWrapper_h_
#define _Ros2TaskWrapper_h_

#include <atomic>
#include <chrono>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <pthread.h>
#include <sched.h>
#include <string>
#include <thread>
#include <vector>

#include "rclcpp/rclcpp.hpp"
#include "ROS2Logger.hpp"

// Defined by linking the cpm_logging target (prod/common/logging).
#ifdef CPM_SPDLOG_LOGGING
#include "Ros2LogBridge.hpp"
#endif

namespace ros2_wrapper
{

class Ros2TaskWrapper : public rclcpp::Node
{
public:
    explicit Ros2TaskWrapper(const std::string& nodeName) : rclcpp::Node(nodeName) {}
    ~Ros2TaskWrapper() override = default;

    // Same shape task::Task used to require of every app.
    virtual bool initialize() = 0;
    virtual bool executive() = 0;
    virtual void cleanup() = 0;

    
    virtual void startExecutiveTimer() = 0;

    // Optional hook for anything that must run before initialize() -- e.g.
    // WeighApp's parseTaskConfiguration(). Default: nothing extra needed.
    virtual bool beforeInitialize() { return true; }

    // Constructs AppT, drives it through the same lifecycle AIS Task used
    // to drive: signals registered up front, beforeInitialize()+initialize(),
    // spin until a shutdown signal , cleanup()
    // with communication still alive, then rclcpp::shutdown() as the last
    // step. Each app's main() becomes a one-line call to this. the lifecycle shape itself lives in
    // runLifecycle() below, which an app overrides only if it needs
    // something other than the default plain-spin loop.
    template<typename AppT>
    static int run(int argc, char** argv, const std::string& defaultIdentity = std::string())
    {
        std::string const rosLogDir = "/tmp/appdata/CPM/log";
        std::string const logFormat = "{date_time_with_ms} | {severity} | {file_name}:{line_number} | {message}";
        setenv("ROS_LOG_DIR", rosLogDir.c_str(), 1);
        setenv("RCUTILS_CONSOLE_OUTPUT_FORMAT", logFormat.c_str(), 1);
        setenv("ROS_AUTOMATIC_DISCOVERY_RANGE", "LOCALHOST", 0);

        std::vector<char*> rosArgv;
        std::string nodeName = parseLegacyInstanceName(argc, argv, rosArgv, defaultIdentity);

#ifdef CPM_SPDLOG_LOGGING
        // Rotating spdlog file logger replaces ROS2's un-rotated per-process log files.
        cpm::logging::LogConfig logConfig = cpm::logging::MakeRos2LogConfig(nodeName);
        cpm::logging::AppLogging::Init(logConfig);
        {
            int logArgc = 0;
            char* const* logArgv = cpm::logging::Ros2LogInitArgs(logArgc);
            rosArgv.insert(rosArgv.end(), logArgv, logArgv + logArgc);
        }
#endif

        int rosArgc = static_cast<int>(rosArgv.size());

        ROS2Logger::Instance().SetFeatureName(nodeName);

        rclcpp::init(rosArgc, rosArgv.data());

        auto app = std::make_shared<AppT>(nodeName);

#ifdef CPM_SPDLOG_LOGGING
        // rclcpp::init() installs rcl's output handler, so the bridge goes in afterwards.
        cpm::logging::InstallRos2LogBridge();
        cpm::logging::ApplyNodeParameters(*app, logConfig);
#endif

        auto executor = std::make_shared<rclcpp::executors::SingleThreadedExecutor>();
        executor->add_node(app);

        bool initialized = app->beforeInitialize() && app->initialize();
        int loopResult = 0;
        if (initialized) {
            loopResult = app->runLifecycle(executor);
        }
        else {
            RCLCPP_ERROR(app->get_logger(), "Failed to initialize %s", nodeName.c_str());
        }

        app->cleanup();
        if (rclcpp::ok()) {
            rclcpp::shutdown();
        }

#ifdef CPM_SPDLOG_LOGGING
        cpm::logging::UninstallRos2LogBridge();
        cpm::logging::AppLogging::Shutdown();
#endif

        return (initialized && loopResult == 0) ? 0 : 1;
    }

    // Default lifecycle: registerSignalHandling() + executor->spin(), exactly
    // what JobMgr/WeighApp/OutputApp/SwitchInputApp already get. Override in
    // a derived app class for a different signal/loop shape.
    virtual int runLifecycle(std::shared_ptr<rclcpp::executors::SingleThreadedExecutor> executor)
    {
        registerSignalHandling(executor);
        startExecutiveTimer();
        executor->spin();
        return 0;
    }

protected:

    // Take one graph snapshot after the application's endpoints have been created.
    // Peer discovery is asynchronous, so peers not yet discovered will be absent.
    void logQosProfilesOnce()
    {
        if (qosProfilesLogged_) {
            return;
        }
        qosProfilesLogged_ = true;

        try {
            const auto topics = get_topic_names_and_types();
            for (const auto& topic : topics) {
                try {
                    const auto publishers = get_publishers_info_by_topic(topic.first);
                    const auto subscriptions = get_subscriptions_info_by_topic(topic.first);
                    const auto isLocal = [this](const rclcpp::TopicEndpointInfo& endpoint) {
                        return endpoint.node_name() == get_name() &&
                               endpoint.node_namespace() == get_namespace();
                    };
                    bool hasLocalEndpoint = false;
                    for (const auto& endpoint : publishers) {
                        hasLocalEndpoint = hasLocalEndpoint || isLocal(endpoint);
                    }
                    for (const auto& endpoint : subscriptions) {
                        hasLocalEndpoint = hasLocalEndpoint || isLocal(endpoint);
                    }
                    if (!hasLocalEndpoint) {
                        continue;
                    }

                    const auto logEndpoint = [this, &topic, &isLocal](const char* role,
                            const rclcpp::TopicEndpointInfo& endpoint) {
                        const auto& qos = endpoint.qos_profile().get_rmw_qos_profile();
                        const char* reliability = qos.reliability == RMW_QOS_POLICY_RELIABILITY_RELIABLE ?
                                "reliable" : (qos.reliability == RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT ?
                                "best_effort" : "other");
                        const char* durability = qos.durability == RMW_QOS_POLICY_DURABILITY_TRANSIENT_LOCAL ?
                                "transient_local" : (qos.durability == RMW_QOS_POLICY_DURABILITY_VOLATILE ?
                                "volatile" : "other");
                        const char* history = qos.history == RMW_QOS_POLICY_HISTORY_KEEP_LAST ?
                                "keep_last" : (qos.history == RMW_QOS_POLICY_HISTORY_KEEP_ALL ?
                                "keep_all" : "other");
                        RCLCPP_ERROR(get_logger(),
                                "QoS snapshot topic=%s type=%s endpoint=%s node=%s%s/%s "
                                "reliability=%s(%d) durability=%s(%d) history=%s(%d) depth=%zu "
                                "deadline=%llu.%09llu lifespan=%llu.%09llu liveliness=%d lease=%llu.%09llu",
                                topic.first.c_str(), endpoint.topic_type().c_str(), role,
                                isLocal(endpoint) ? "[local]" : "[peer]",
                                endpoint.node_namespace().c_str(), endpoint.node_name().c_str(),
                                reliability, static_cast<int>(qos.reliability),
                                durability, static_cast<int>(qos.durability),
                                history, static_cast<int>(qos.history), qos.depth,
                                static_cast<unsigned long long>(qos.deadline.sec),
                                static_cast<unsigned long long>(qos.deadline.nsec),
                                static_cast<unsigned long long>(qos.lifespan.sec),
                                static_cast<unsigned long long>(qos.lifespan.nsec),
                                static_cast<int>(qos.liveliness),
                                static_cast<unsigned long long>(qos.liveliness_lease_duration.sec),
                                static_cast<unsigned long long>(qos.liveliness_lease_duration.nsec));
                    };
                    for (const auto& endpoint : publishers) {
                        logEndpoint("publisher", endpoint);
                    }
                    for (const auto& endpoint : subscriptions) {
                        logEndpoint("subscription", endpoint);
                    }
                }
                catch (const std::exception& e) {
                    RCLCPP_ERROR(get_logger(), "Failed to query QoS for topic %s: %s",
                            topic.first.c_str(), e.what());
                }
            }
        }
        catch (const std::exception& e) {
            RCLCPP_ERROR(get_logger(), "Failed to obtain QoS graph snapshot: %s", e.what());
        }
    }

    void createExecutiveTimer(double cycleRateHz)
    {
        if (cycleRateHz <= 0.0) {
            RCLCPP_WARN(get_logger(), "Invalid cycle rate %f, defaulting to 10 Hz", cycleRateHz);
            cycleRateHz = 10.0;
        }

        const auto period = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::duration<double>(1.0 / cycleRateHz));
        executiveTimer_ = create_wall_timer(period, [this]() {
            if (!executive()) {
                RCLCPP_ERROR(get_logger(), "%s executive failed", get_name());
            }
        });
    }

    // Matches AIS TaskCore's sched_setscheduler(policy, priority) call --
    // same POSIX mechanism, invoked directly instead of through task::Task
    // reading it from .rb.
    bool applyRealtimeScheduling(int policy, int priority)
    {
        sched_param schedParam{};
        schedParam.sched_priority = priority;
        if (0 != pthread_setschedparam(pthread_self(), policy, &schedParam)) {
            RCLCPP_ERROR(get_logger(), "Failed to set scheduling policy %d / priority %d: %s",
                    policy, priority, std::strerror(errno));
            return false;
        }
        return true;
    }

    // Same as above, but takes the policy as a string -- matches the exact
    // values AIS .rb files use ("scheduler" => "SCHED_RR" etc.)
    bool applyRealtimeScheduling(const std::string& policyName, int priority)
    {
        int policy = SCHED_RR;
        if (policyName == "SCHED_RR") {
            policy = SCHED_RR;
        }
        else if (policyName == "SCHED_FIFO") {
            policy = SCHED_FIFO;
        }
        else if (policyName == "SCHED_OTHER") {
            policy = SCHED_OTHER;
        }
        else {
            RCLCPP_WARN(get_logger(), "Unrecognized scheduler policy '%s', defaulting to SCHED_RR",
                    policyName.c_str());
        }
        return applyRealtimeScheduling(policy, priority);
    }

    rclcpp::TimerBase::SharedPtr executiveTimer_;

    // Exposed protected (not private) so a derived app's overridden
    // runLifecycle() can reuse the same signal-thread helper.
    //
    // Reproduces ais_task/ais/task/sigcatch.cpp exactly: block the exit
    // signals on every thread, hand them to one dedicated thread via
    // sigwait(). 1st/2nd signal interrupts the executor; 3rd forces an
    // immediate exit with no cleanup, matching AIS's documented behavior.
    static void registerSignalHandling(std::shared_ptr<rclcpp::Executor> executor)
    {
        sigset_t signalSet;
        sigemptyset(&signalSet);
        sigaddset(&signalSet, SIGINT);
        sigaddset(&signalSet, SIGTERM);
        sigaddset(&signalSet, SIGQUIT);
        pthread_sigmask(SIG_BLOCK, &signalSet, nullptr);

        std::thread signalThread([executor]() {
            static std::atomic<uint32_t> signalsCaught{0};
            constexpr uint32_t maxExitSignalsToCatch = 3;

            sigset_t waitSet;
            int signalNumber = 0;
            for (;;) {
                sigemptyset(&waitSet);
                sigaddset(&waitSet, SIGINT);
                sigaddset(&waitSet, SIGTERM);
                sigaddset(&waitSet, SIGQUIT);
                sigwait(&waitSet, &signalNumber);

                if (signalNumber == SIGINT || signalNumber == SIGTERM || signalNumber == SIGQUIT) {
                    if (++signalsCaught >= maxExitSignalsToCatch) {
                        std::exit(1);
                    }
                    executor->cancel();
                }
            }
        });
        signalThread.detach();
    }

private:

    bool qosProfilesLogged_ = false;

    static std::string parseLegacyInstanceName(int argc, char** argv, std::vector<char*>& rosArgv,
            const std::string& defaultIdentity = std::string(), bool validateInstance = false,
            bool* argumentsValid = nullptr)
    {
        std::string nodeName = defaultIdentity.empty() ? (argc > 0 ? argv[0] : "ros2_task") : defaultIdentity;
        rosArgv.push_back(argv[0]);

        for (int idx = 1; idx < argc; ++idx) {
            const std::string arg(argv[idx]);

            if ((arg == "--instance") || (arg == "--instanceName")) {
                if ((idx + 1) < argc) {
                    nodeName = argv[++idx];
                }
                else if (validateInstance && argumentsValid) {
                    *argumentsValid = false;
                }
                continue;
            }

            const std::string instancePrefix = "--instance=";
            const std::string instanceNamePrefix = "--instanceName=";
            if (0 == arg.find(instancePrefix)) {
                nodeName = arg.substr(instancePrefix.size());
                continue;
            }
            if (0 == arg.find(instanceNamePrefix)) {
                nodeName = arg.substr(instanceNamePrefix.size());
                continue;
            }

            rosArgv.push_back(argv[idx]);
        }

        return nodeName;
    }
};

} // namespace ros2_wrapper

#endif // _Ros2TaskWrapper_h_

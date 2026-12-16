///////////////////////////////////////////////////////////////////////////////
/// @file RosInputInterface.h
/// @brief DDS-backed drop-in replacement for
///        interfaces::baseTypes::InputInterface<T>.
///
/// Polling implementation:
///   - get() takes one available sample from the DDS subscription history.
///   - Repeated calls drain the history in middleware delivery order.
///   - History capacity and overflow are governed by the subscription QoS.
///
/// Supports ROS 2 native QoS overrides.
///////////////////////////////////////////////////////////////////////////////
 
#ifndef _RosInputInterface_h_
#define _RosInputInterface_h_

#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
 
#include "rclcpp/rclcpp.hpp"
#include "rclcpp/qos_overriding_options.hpp"
#include "Ros2BagInterface.h"

namespace ros2_wrapper
{
 
template<typename T>
class RosInputInterface
{
public:
    RosInputInterface(
        const rclcpp::Node::SharedPtr& node,
        const std::string& topicName,
        size_t qosDepth = 1)
        : RosInputInterface(node, topicName,
              rclcpp::QoS(rclcpp::KeepLast(qosDepth)).reliable().durability_volatile(),
              "", "mcap")
    {}

    RosInputInterface(
        const rclcpp::Node::SharedPtr& node,
        const std::string& topicName,
        const std::string& bagPath,
        const std::string& storageId = "mcap")
        : RosInputInterface(node, topicName,
              rclcpp::QoS(rclcpp::KeepLast(1)).reliable().durability_volatile(),
              bagPath, storageId)
    {}

    RosInputInterface(
        const rclcpp::Node::SharedPtr& node,
        const std::string& topicName,
        const rclcpp::QoS& qos,
        const std::string& bagPath = "",
        const std::string& storageId = "mcap")
        : node_(node), topicName_(topicName)
    {
        rclcpp::SubscriptionOptions subOptions;
        // The executor must not take messages from this subscription: get()
        // is the sole consumer of its DDS history.
        callbackGroup_ = node->create_callback_group(
            rclcpp::CallbackGroupType::MutuallyExclusive, false);
        subOptions.callback_group = callbackGroup_;
        // take() reads the middleware subscription, not an intra-process buffer.
        subOptions.use_intra_process_comm = rclcpp::IntraProcessSetting::Disable;

        subOptions.qos_overriding_options =
            rclcpp::QosOverridingOptions(
                {
                    rclcpp::QosPolicyKind::History,
                    rclcpp::QosPolicyKind::Depth,
                    rclcpp::QosPolicyKind::Reliability,
                    rclcpp::QosPolicyKind::Durability
                });

        subscription_ =
            node->create_subscription<T>(
                topicName,
                qos,
                [](const typename T::SharedPtr) {},
                subOptions);

        if (!bagPath.empty() && !StartRecording(bagPath, storageId)) {
            RCLCPP_ERROR(rclcpp::get_logger("RosInputInterface"),
                         "Recording disabled for topic '%s'; continuing normally", topicName.c_str());
        }
    }

    ~RosInputInterface()
    {
        recordingSubscription_.reset();
        subscription_.reset();
        StopRecording();
    }

    bool get(T& data)
    {
        std::lock_guard<std::mutex> lock(dataMutex_);

        rclcpp::MessageInfo info;
        return subscription_->take(data, info);
    }

    const std::string& topicName() const
    {
        return topicName_;
    }

    bool StartRecording(const std::string& bagPath, const std::string& storageId = "mcap")
    {
        std::lock_guard<std::mutex> lock(recordingMutex_);
        if (recordingEnabled_) return true;
        try {
            auto bag = std::make_unique<Ros2BagInterface<T>>(topicName_);
            if (!bag->StartRecording(bagPath, storageId)) return false;
            bagInterface_ = std::move(bag);
            recordingEnabled_ = true;
            auto node = node_.lock();
            if (!node) throw std::runtime_error("ROS node is no longer available");
            rclcpp::SubscriptionOptions options;
            options.use_intra_process_comm = rclcpp::IntraProcessSetting::Disable;
            recordingSubscription_ = node->create_subscription<T>(
                topicName_, subscription_->get_actual_qos(),
                [this](const typename T::SharedPtr msg) {
                    std::lock_guard<std::mutex> recordingLock(recordingMutex_);
                    if (!recordingEnabled_) return;
                    try {
                        if (!bagInterface_->RecordMessage(*msg)) {
                            RCLCPP_ERROR(rclcpp::get_logger("RosInputInterface"),
                                         "Failed to record topic '%s'", topicName_.c_str());
                            recordingEnabled_ = false;
                        }
                    } catch (const std::exception& e) {
                        RCLCPP_ERROR(rclcpp::get_logger("RosInputInterface"),
                                     "Failed to record topic '%s': %s", topicName_.c_str(), e.what());
                        recordingEnabled_ = false;
                    }
                }, options);
            return true;
        } catch (const std::exception& e) {
            recordingEnabled_ = false;
            bagInterface_.reset();
            RCLCPP_ERROR(rclcpp::get_logger("RosInputInterface"),
                         "Failed to start recording '%s': %s", topicName_.c_str(), e.what());
            return false;
        }
    }

    void StopRecording()
    {
        recordingSubscription_.reset();
        std::lock_guard<std::mutex> lock(recordingMutex_);
        recordingEnabled_ = false;
        bagInterface_.reset();
    }

private:

    std::mutex dataMutex_;
    std::mutex recordingMutex_;
    rclcpp::CallbackGroup::SharedPtr callbackGroup_;
    typename rclcpp::Subscription<T>::SharedPtr subscription_;
    typename rclcpp::Subscription<T>::SharedPtr recordingSubscription_;
    rclcpp::Node::WeakPtr node_;
    std::unique_ptr<Ros2BagInterface<T>> bagInterface_;
    std::string topicName_;
    bool recordingEnabled_ = false;
};
 
} // namespace ros2_wrapper
 
#endif // _RosInputInterface_h_
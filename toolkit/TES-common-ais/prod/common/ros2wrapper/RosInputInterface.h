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
#include <string>
 
#include "rclcpp/rclcpp.hpp"
#include "rclcpp/qos_overriding_options.hpp"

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
              rclcpp::QoS(rclcpp::KeepLast(qosDepth)).reliable().durability_volatile())
    {}

    RosInputInterface(
        const rclcpp::Node::SharedPtr& node,
        const std::string& topicName,
          const rclcpp::QoS& qos)
        : topicName_(topicName)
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
    }

    ~RosInputInterface()
    {
        subscription_.reset();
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

private:

    std::mutex dataMutex_;
    rclcpp::CallbackGroup::SharedPtr callbackGroup_;
    typename rclcpp::Subscription<T>::SharedPtr subscription_;
    std::string topicName_;
};
 
} // namespace ros2_wrapper
 
#endif // _RosInputInterface_h_
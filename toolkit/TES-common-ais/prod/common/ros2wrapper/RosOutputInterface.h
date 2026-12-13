///////////////////////////////////////////////////////////////////////////////
/// @file RosOutputInterface.h
/// @brief DDS-backed drop-in replacement for
///        interfaces::baseTypes::OutputInterface<T>.
///
/// Features:
///   - Same publish(const T&) API as OutputInterface<T>.
///   - ROS 2 native QoS override support.
///   - Topic remapping handled by ROS.
///   - Safe publisher creation and publish operations.
///////////////////////////////////////////////////////////////////////////////
 
#ifndef _RosOutputInterface_h_
#define _RosOutputInterface_h_

#include <stdexcept>
#include <string>
 
#include "rclcpp/rclcpp.hpp"
#include "rclcpp/qos_overriding_options.hpp"

namespace ros2_wrapper
{
 
template<typename T>
class RosOutputInterface
{
public:

    RosOutputInterface(
        const rclcpp::Node::SharedPtr& node,
        const std::string& topicName,
        size_t qosDepth = 1)
        : topicName_(topicName)
    {
        if (!node)
        {
            throw std::invalid_argument(
                "RosOutputInterface: node is null");
        }

        auto qos =
            rclcpp::QoS(rclcpp::KeepLast(qosDepth))
                .reliable()
                .durability_volatile();

        createPublisher(node, qos);
    }

    RosOutputInterface(
        const rclcpp::Node::SharedPtr& node,
        const std::string& topicName,
        const rclcpp::QoS& qos)
        : topicName_(topicName)
    {
        if (!node)
        {
            throw std::invalid_argument(
                "RosOutputInterface: node is null");
        }

        createPublisher(node, qos);
    }

    bool publish(const T& data)
    {
        try
        {
            publisher_->publish(data);
            return true;
        }
        catch (const std::exception&)
        {
            // Mirrors the real OutputInterface<T>::publish()
            return false;
        }
    }

    const std::string& topicName() const
    {
        return topicName_;
    }

private:

    void createPublisher(
        const rclcpp::Node::SharedPtr& node,
        const rclcpp::QoS& qos)
    {
        rclcpp::PublisherOptions pubOptions;

        pubOptions.qos_overriding_options =
            rclcpp::QosOverridingOptions(
                {
                    rclcpp::QosPolicyKind::History,
                    rclcpp::QosPolicyKind::Depth,
                    rclcpp::QosPolicyKind::Reliability,
                    rclcpp::QosPolicyKind::Durability
                });

        publisher_ =
            node->create_publisher<T>(
                topicName_,
                qos,
                pubOptions);
    }

private:

    typename rclcpp::Publisher<T>::SharedPtr publisher_{};

    std::string topicName_;
};
 
} // namespace ros2_wrapper
 
#endif // _RosOutputInterface_h_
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

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
 
#include "rclcpp/rclcpp.hpp"
#include "Ros2BagInterface.h"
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
        : node_(node), topicName_(topicName), bagInterface_(topicName)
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
        : node_(node), topicName_(topicName),bagInterface_(topicName)
    {
        if (!node)
        {
            throw std::invalid_argument(
                "RosOutputInterface: node is null");
        }

        createPublisher(node, qos);
    }

    ~RosOutputInterface()
    {
        StopPlayback();
        StopRecording();
    }

    bool publish(const T& data)
    {
        try
        {
            std::lock_guard<std::mutex> lock(playbackMutex_);
            if (playbackEnabled_) return true;
            publisher_->publish(data);
            if (recordingEnabled_)
            {
                try
                {
                    if (!recordingBag_->RecordMessage(data))
                    {
                        RCLCPP_ERROR(rclcpp::get_logger("RosOutputInterface"),
                                     "Failed to record output '%s'; disabling recording", topicName_.c_str());
                        recordingEnabled_ = false;
                    }
                }
                catch (const std::exception& e)
                {
                    RCLCPP_ERROR(rclcpp::get_logger("RosOutputInterface"),
                                 "Failed to record output '%s': %s; disabling recording", topicName_.c_str(), e.what());
                    recordingEnabled_ = false;
                }
            }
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

    bool StartRecording(const std::string& bagPath, const std::string& storageId = "mcap")
    {
        std::lock_guard<std::mutex> lock(playbackMutex_);
        if (recordingEnabled_) return true;
        try
        {
            auto bag = std::make_unique<Ros2BagInterface<T>>(topicName_);
            if (!bag->StartRecording(bagPath, storageId)) return false;
            recordingBag_ = std::move(bag);
            recordingEnabled_ = true;
            return true;
        }
        catch (const std::exception& e)
        {
            RCLCPP_ERROR(rclcpp::get_logger("RosOutputInterface"),
                         "Cannot start recording output '%s': %s", topicName_.c_str(), e.what());
            return false;
        }
    }

    void StopRecording()
    {
        std::lock_guard<std::mutex> lock(playbackMutex_);
        recordingEnabled_ = false;
        recordingBag_.reset();
    }

    bool StartPlayback(const std::string& bagPath)
    {
        std::lock_guard<std::mutex> lock(playbackMutex_);
        try {
            if (playbackEnabled_) return true;
            auto node = node_.lock();
            if (!node || !bagInterface_.StartPlayback(bagPath)) return false;
            pendingMessage_ = std::make_unique<T>();
            if (!bagInterface_.GetPlaybackMessage(*pendingMessage_, firstTimestamp_)) {
                pendingMessage_.reset();
                bagInterface_.StopPlayback();
                return false;
            }
            pendingTimestamp_ = firstTimestamp_;
            playbackStart_ = std::chrono::steady_clock::now();
            playbackEnabled_ = true;
            playbackTimer_ = node->create_wall_timer(std::chrono::milliseconds(10), [this]() {
                std::lock_guard<std::mutex> timerLock(playbackMutex_);
                if (!playbackEnabled_) return;
                try {
                    // Bound work per tick and never sleep in the application executor.
                    for (int count = 0; count < 64 && pendingMessage_; ++count) {
                        const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::steady_clock::now() - playbackStart_).count();
                        if (pendingTimestamp_ > firstTimestamp_ &&
                            static_cast<uint64_t>(pendingTimestamp_) - static_cast<uint64_t>(firstTimestamp_) >
                                static_cast<uint64_t>(elapsed)) break;
                        publisher_->publish(*pendingMessage_);
                        if (!bagInterface_.GetPlaybackMessage(*pendingMessage_, pendingTimestamp_)) {
                            playbackEnabled_ = false;
                            playbackTimer_->cancel();
                            pendingMessage_.reset();
                            bagInterface_.StopPlayback();
                        }
                    }
                } catch (const std::exception& e) {
                    RCLCPP_ERROR(rclcpp::get_logger("RosOutputInterface"),
                                 "Playback failed for '%s': %s; resuming live output", topicName_.c_str(), e.what());
                    playbackEnabled_ = false;
                    playbackTimer_->cancel();
                    pendingMessage_.reset();
                    bagInterface_.StopPlayback();
                }
            });
            return true;
        } catch (const std::exception& e) {
            RCLCPP_ERROR(rclcpp::get_logger("RosOutputInterface"),
                         "Cannot start playback for '%s': %s; continuing live output", topicName_.c_str(), e.what());
            playbackEnabled_ = false;
            pendingMessage_.reset();
            bagInterface_.StopPlayback();
            return false;
        }
    }

    void StopPlayback()
    {
        std::lock_guard<std::mutex> lock(playbackMutex_);
        if (playbackTimer_) playbackTimer_->cancel();
        playbackTimer_.reset();
        bagInterface_.StopPlayback();
        pendingMessage_.reset();
        playbackEnabled_ = false;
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

    rclcpp::Node::WeakPtr node_;
    std::string topicName_;
    Ros2BagInterface<T> bagInterface_;
    std::unique_ptr<Ros2BagInterface<T>> recordingBag_;
    bool recordingEnabled_{false};
    std::mutex playbackMutex_;
    rclcpp::TimerBase::SharedPtr playbackTimer_;
    std::unique_ptr<T> pendingMessage_;
    int64_t firstTimestamp_{0};
    int64_t pendingTimestamp_{0};
    std::chrono::steady_clock::time_point playbackStart_;
    bool playbackEnabled_{false};
};
 
} // namespace ros2_wrapper
 
#endif // _RosOutputInterface_h_
// Generic ROS2 bag helper class that provides timestamp-preserving
// recording and playback support for any ROS message type T using
// rosbag2_cpp APIs.

#ifndef _Ros2BagInterface_h_
#define _Ros2BagInterface_h_

#include <chrono>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

#include <rclcpp/rclcpp.hpp>
#include <rclcpp/serialization.hpp>
#include <rclcpp/serialized_message.hpp>
#include <rosidl_runtime_cpp/traits.hpp>
#include <rosbag2_cpp/converter_options.hpp>
#include <rosbag2_cpp/reader.hpp>
#include <rosbag2_cpp/writer.hpp>
#include <rosbag2_storage/storage_options.hpp>
#include <rosbag2_storage/storage_filter.hpp>
#include <rosbag2_storage/topic_metadata.hpp>

#include "ROS2Logger.hpp"

namespace ros2_wrapper
{

template<typename T>
class Ros2BagInterface
{
public:
    // Create a ROS2 bag interface for the specified topic.
    explicit Ros2BagInterface(const std::string& topicName)
        : topicName_(topicName)
    {
    }

    // Start recording messages to the specified bag path.
    bool StartRecording(const std::string& bagPath, const std::string& storageId = "mcap")
    {
        if (bagPath.empty() || storageId.empty())
        {
            return false;
        }
        auto writer = std::make_unique<rosbag2_cpp::Writer>();
        rosbag2_storage::StorageOptions storageOptions;
        storageOptions.uri = bagPath;
        storageOptions.storage_id = storageId;

        rosbag2_cpp::ConverterOptions converterOptions;
        converterOptions.input_serialization_format = "cdr";
        converterOptions.output_serialization_format = "cdr";

        writer->open(storageOptions, converterOptions);

        rosbag2_storage::TopicMetadata topicMetadata;
        topicMetadata.name = topicName_;
        topicMetadata.type = rosidl_generator_traits::name<T>();
        topicMetadata.serialization_format = "cdr";

        writer->create_topic(topicMetadata);
        writer_ = std::move(writer);

        return true;
    }

    // Stop recording and close the current bag.
    void StopRecording()
    {
        writer_.reset();
    }

    // Record the input ROS message data with a timestamp.
    bool RecordMessage(const T& data)
    {
        if (!writer_)
        {
            return false;
        }

        auto serializedMessage = std::make_shared<rclcpp::SerializedMessage>();

        serializer_.serialize_message(
            &data,
            serializedMessage.get());

        writer_->write(
            serializedMessage,
            topicName_,
            rosidl_generator_traits::name<T>(),
            rclcpp::Clock().now());

        return true;
    }

    // Start playback from the recorded bag at bagPath
    bool StartPlayback(const std::string& bagPath)
    {
        if (bagPath.empty())
        {
            return false;
        }
        reader_ = std::make_unique<rosbag2_cpp::Reader>();

        if (!reader_)
        {
            RCLCPP_ERROR(
            ROS2Logger::Instance().GetLogger(),
            "Failed to create rosbag reader");
            return false;
        }

        rosbag2_storage::StorageOptions storageOptions;
        storageOptions.uri = bagPath;
        storageOptions.storage_id = "mcap";

        rosbag2_cpp::ConverterOptions converterOptions;
        converterOptions.input_serialization_format = "cdr";
        converterOptions.output_serialization_format = "cdr";

        reader_->open(storageOptions, converterOptions);
        bool typeMatches = false;
        for (const auto& topic : reader_->get_all_topics_and_types())
        {
            if ((topic.name == topicName_ || topic.name == "/" + topicName_) &&
                topic.type == rosidl_generator_traits::name<T>())
            {
                typeMatches = true;
                break;
            }
        }
        if (!typeMatches)
        {
            reader_.reset();
            return false;
        }
        rosbag2_storage::StorageFilter filter;
        filter.topics.push_back(topicName_);
        if (!topicName_.empty() && topicName_.front() != '/')
        {
            filter.topics.push_back("/" + topicName_);
        }
        reader_->set_filter(filter);
        // Check if bag contains any messages
        if (!reader_->has_next())
        {
        RCLCPP_WARN(
            ROS2Logger::Instance().GetLogger(),
            "No messages found in bag: %s",
            bagPath.c_str());

        reader_.reset();
        return false;
        }

        firstPlaybackMessage_ = true;

        return true;
    }

    // Stop playback and release reader resources
    void StopPlayback()
    {
        reader_.reset();
        firstPlaybackMessage_ = true;
        firstTimestamp_ = 0;
    }

    // Read one message without waiting; the caller schedules it by timestamp.
    bool GetPlaybackMessage(T& data, int64_t& timestamp)
    {
        if (!reader_)
        {
            return false;
        }

        if (!reader_->has_next())
        {
            return false;
        }

        auto bagMessage = reader_->read_next();
        if (!bagMessage || !bagMessage->serialized_data)
        {
            throw std::runtime_error("Invalid serialized bag message");
        }

        timestamp = bagMessage->recv_timestamp;
        rclcpp::SerializedMessage serializedMessage(*bagMessage->serialized_data);
        serializer_.deserialize_message(&serializedMessage, &data);

        return true;
    }

private:
    // Topic associated with this bag interface
    std::string topicName_;
    // Writer used to record messages into the bag
    std::unique_ptr<rosbag2_cpp::Writer> writer_;
    // Reader used to retrieve recorded messages
    std::unique_ptr<rosbag2_cpp::Reader> reader_;
    // Serializer/deserializer for ROS message type T
    rclcpp::Serialization<T> serializer_;
    // Tracks the first playback message
    bool firstPlaybackMessage_{true};
    // Timestamp of the first recorded message
    int64_t firstTimestamp_{0};
    // Reference time used to preserve playback timing
    std::chrono::steady_clock::time_point playbackStartTime_;
};

} // namespace ros2_wrapper

#endif
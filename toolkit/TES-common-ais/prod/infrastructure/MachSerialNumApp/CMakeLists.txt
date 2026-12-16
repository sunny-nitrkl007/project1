cmake_minimum_required(VERSION 3.16)

project(MachSerialNumApp LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

#
# ConfigFileWriter has no ROS or AIS dependency; build it as a static library
# so it can also be unit tested on the host.
#
add_library(machSerialNumConfigFileWriter STATIC
    ConfigFileWriter.cpp
)
target_include_directories(machSerialNumConfigFileWriter PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

option(MACH_SERIAL_NUM_APP_BUILD_TESTS "Build the ConfigFileWriter host unit test" OFF)
if(MACH_SERIAL_NUM_APP_BUILD_TESTS)
    enable_testing()
    add_executable(ConfigFileWriterTests tests/ConfigFileWriterTests.cpp)
    target_link_libraries(ConfigFileWriterTests PRIVATE machSerialNumConfigFileWriter)
    add_test(NAME ConfigFileWriterTests COMMAND ConfigFileWriterTests)
endif()

#
# ROS2 application. Configured from TES-common-ais/apps/CMakeLists.txt, which
# provides SSP_DIR; skipped when only the host test is built.
#
if(NOT SSP_DIR AND DEFINED ENV{SSP_DIR})
    set(SSP_DIR "$ENV{SSP_DIR}")
endif()

if(NOT SSP_DIR)
    message(STATUS "SSP_DIR not set: building ConfigFileWriter only")
    return()
endif()

find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(rosbag2_cpp REQUIRED)

set(MACH_SERIAL_NUM_APP_OUTPUT_DIR "${SSP_DIR}/eta-ais/build-A7H4-adv/bin" CACHE PATH
    "Output directory for the MachSerialNumApp binary")

file(GLOB CPM_COMMON_INTERFACE_LIBS
    "${SSP_DIR}/ros2_models/lib/cpm_common_interfaces/lib*.so"
)
list(FILTER CPM_COMMON_INTERFACE_LIBS EXCLUDE REGEX ".*generator_py.*")
if(NOT CPM_COMMON_INTERFACE_LIBS)
    message(FATAL_ERROR "Missing generated cpm_common_interfaces libraries in ${SSP_DIR}/ros2_models/lib/cpm_common_interfaces")
endif()

add_executable(MachSerialNumApp
    MachSerialNumApp.cpp
)

target_include_directories(MachSerialNumApp PRIVATE
    "${SSP_DIR}/ros2_models/include"
    "${SSP_DIR}/TES-common-ais/prod/common"
)

target_link_directories(MachSerialNumApp PRIVATE
    "${SSP_DIR}/ros2_models/lib/cpm_common_interfaces"
    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/sdk/ais-sdk-aarch64-a/amd64/host/usr/aarch64-linux-gnu/sysroot/usr/lib"
    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/sdk/ais-sdk-aarch64-a/amd64/host/usr/aarch64-linux-gnu/sysroot/usr/lib/aarch64-linux-gnu"
)

target_link_libraries(MachSerialNumApp PRIVATE
    machSerialNumConfigFileWriter
    ${CPM_COMMON_INTERFACE_LIBS}
    pthread
    rclcpp::rclcpp
    rosbag2_cpp::rosbag2_cpp
)

target_link_options(MachSerialNumApp PRIVATE
    "-Wl,-rpath-link,${SSP_DIR}/eta-ais/build-A7H4-adv/lib"
    "-Wl,-rpath-link,${SSP_DIR}/eta-ais/build-A7H4-adv/ext/sdk/ais-sdk-aarch64-a/amd64/host/usr/aarch64-linux-gnu/sysroot/usr/lib/aarch64-linux-gnu"
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(MachSerialNumApp PRIVATE -Wall -Wextra)
endif()

set_target_properties(MachSerialNumApp PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${MACH_SERIAL_NUM_APP_OUTPUT_DIR}"
)

install(
    TARGETS MachSerialNumApp
    RUNTIME DESTINATION bin
)

# CMake build of RemotePrinterApp - base output of cmake_build.py (piece BUILD-01, skill ros2-cmake-build).
# Pattern: CPM-Loader-ais/apps/LpsSaJobMgrApp/CMakeLists.txt, TES-common-ais/apps/OutputApp/CMakeLists.txt.
# Sources, include folders and libraries come from TES-common-ais/apps/RemotePrinterApp/SConscript; review before building.
cmake_minimum_required(VERSION 3.16)

project(RemotePrinterApp LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

#
# Environment variables
#
if(NOT SSP_DIR AND DEFINED ENV{SSP_DIR})
    set(SSP_DIR "$ENV{SSP_DIR}")
endif()

if(NOT TES_COMMON_DIR AND DEFINED ENV{TES_COMMON_DIR})
    set(TES_COMMON_DIR "$ENV{TES_COMMON_DIR}")
endif()

message(STATUS "SSP_DIR       : ${SSP_DIR}")
message(STATUS "TES_COMMON_DIR: ${TES_COMMON_DIR}")

if(NOT SSP_DIR)
    message(FATAL_ERROR "Set SSP_DIR to the root of the SSP source tree")
endif()

if(NOT TES_COMMON_DIR)
    message(FATAL_ERROR "Set TES_COMMON_DIR to the TES-common-ais source tree")
endif()

find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(Boost REQUIRED COMPONENTS filesystem date_time)

#
# ROS2 include roots
#
set(ROS2_MODELS_INCLUDES
    "${SSP_DIR}/ros2_models/include"
)

file(GLOB CPM_COMMON_INTERFACES_LIBS
    "${SSP_DIR}/ros2_models/lib/cpm_common_interfaces/lib*.so"
)

list(FILTER CPM_COMMON_INTERFACES_LIBS
     EXCLUDE REGEX ".*generator_py.*")

# protobuf 5.27.0 (Gen7 middleware vendoring) depends on Abseil headers/libs
file(GLOB ABSEIL_LIBS
    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/gen7_conan_cache/abseil_20250127_0/Linux/armv8/RelWithDebInfo/lib/libabsl_*.so"
    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/gen7_conan_cache/abseil_20250127_0/Linux/armv8/RelWithDebInfo/lib/libabsl_*.a"
)

#
# Folders outside the app (from TES-common-ais/apps/RemotePrinterApp/SConscript)
#
foreach(_required_path
    "${SSP_DIR}/TES-common-ais/prod/common"
)
    if(NOT IS_DIRECTORY "${_required_path}")
        message(FATAL_ERROR "Required directory missing: ${_required_path}")
    endif()
endforeach()

#
# Sources (from TES-common-ais/apps/RemotePrinterApp/SConscript)
#
set(app_sources
    "${CMAKE_CURRENT_SOURCE_DIR}/RemotePrinterApp.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/RemotePrinterRosConverters.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Payload/Payload.pb.cc"
)

add_executable(RemotePrinterApp
    ${app_sources}
)

#
# Includes
#
target_include_directories(RemotePrinterApp PRIVATE
    ${ROS2_MODELS_INCLUDES}
    "${SSP_DIR}/TES-common-ais/prod/common/ros2wrapper"
    "${SSP_DIR}/CPM-Loader-ais/prod/common/ros2wrapper"
    "${SSP_DIR}/CPM-Loader-ais/prod/common"
    "${TES_COMMON_DIR}/prod/common"
    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/gen7_conan_cache/protobuf_5_27_0/Linux/armv8/RelWithDebInfo/include"
    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/gen7_conan_cache/abseil_20250127_0/Linux/armv8/RelWithDebInfo/include"
)

#
# Link directories
##
# Link directories
##
target_link_directories(RemotePrinterApp PRIVATE
    "${SSP_DIR}/ros2_models/lib/cpm_common_interfaces"
    "${SSP_DIR}/eta-ais/build-A7H4-adv/lib"
    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/sdk/ais-sdk-aarch64-a/amd64/host/usr/aarch64-linux-gnu/sysroot/usr/lib"
    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/sdk/ais-sdk-aarch64-a/amd64/host/usr/aarch64-linux-gnu/sysroot/usr/lib/aarch64-linux-gnu"
    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/sdk/ais-sdk-aarch64-a/amd64/host/usr/aarch64-linux-gnu/sysroot/opt/cat/ais/lib"
    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/gen7_conan_cache/protobuf_5_27_0/Linux/armv8/RelWithDebInfo/lib"
    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/gen7_conan_cache/abseil_20250127_0/Linux/armv8/RelWithDebInfo/lib"
)

target_link_libraries(RemotePrinterApp PRIVATE
    ${CPM_COMMON_INTERFACES_LIBS}
    protobuf
    ${ABSEIL_LIBS}
    Boost::filesystem
    Boost::date_time
    pthread
    rclcpp::rclcpp
)

target_link_options(RemotePrinterApp PRIVATE
    "-Wl,-rpath-link,${SSP_DIR}/eta-ais/build-A7H4-adv/lib"
    "-Wl,-rpath-link,${SSP_DIR}/eta-ais/build-A7H4-adv/ext/sdk/ais-sdk-aarch64-a/amd64/host/usr/aarch64-linux-gnu/sysroot/usr/lib/aarch64-linux-gnu"
)

target_compile_definitions(RemotePrinterApp PRIVATE
    RAPIDJSON_HAS_STDSTRING=1
    AIS_SERIALIZATION_INCLUDE_BOOST_ARCHIVE
)

#
# Compiler flags
#
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang"
   AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")

    target_compile_options(RemotePrinterApp PRIVATE
        -fpermissive
        -Wno-unused-function
        -Wno-deprecated-declarations
    )

endif()

set_target_properties(RemotePrinterApp PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY
        "${SSP_DIR}/eta-ais/build-A7H4-adv/bin"
)

#
# Runtime libraries next to the build libraries (build_rules.yaml post_build_copy)
#
if(EXISTS "${SSP_DIR}/dependencies/cate_ros2_1.0.1/lib")
    add_custom_command(TARGET RemotePrinterApp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SSP_DIR}/eta-ais/build-A7H4-adv/lib"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${SSP_DIR}/dependencies/cate_ros2_1.0.1/lib" "${SSP_DIR}/eta-ais/build-A7H4-adv/lib"
    )
endif()

install(TARGETS RemotePrinterApp RUNTIME DESTINATION bin)

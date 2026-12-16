cmake_minimum_required(VERSION 3.16)

project(LpsSaJobMgrApp LANGUAGES C CXX)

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

#
# Validate AIS variables
#
foreach(var
    AIS_PC_SSP_CONTENT
    AIS_CORETECH_CONTENT
    AIS_MC_CONTENT
    AIS_PC_CONTENT
    AIS_PLATFORM_COMMON_CONTENT
)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is not defined")
    endif()
endforeach()

#
# Boost
#

find_package(ament_cmake REQUIRED)
find_package(rclcpp REQUIRED)
find_package(rosbag2_cpp REQUIRED)
#
# Rotating spdlog logger bridged to RCLCPP_* (see prod/common/logging)
#
if(NOT TARGET cpm_logging)
    add_subdirectory("${SSP_DIR}/TES-common-ais/prod/common/logging"
                     "${CMAKE_BINARY_DIR}/cpm_logging")
endif()

find_package(Boost REQUIRED COMPONENTS
    filesystem
    serialization
    thread
    program_options
    system
    chrono
    date_time
    atomic
)

#
# ROS2 include roots
#



set(ROS2_MODELS_INCLUDES
    "${SSP_DIR}/ros2_models/include"
)

set(BOOST_CPM_INCLUDE_DIR
    "${SSP_DIR}/CPM-Loader-ais/apps/include"
)

#
# ROS2 interface libraries
#
file(GLOB CPM_COMMON_INTERFACE_LIBS
    "${SSP_DIR}/ros2_models/lib/cpm_common_interfaces/lib*.so"
)

list(FILTER CPM_COMMON_INTERFACE_LIBS
     EXCLUDE REGEX ".*generator_py.*")

file(GLOB JOB_MGR_INTERFACE_LIBS
    "${SSP_DIR}/ros2_models/lib/job_mgr_interfaces/lib*.so"
)

list(FILTER JOB_MGR_INTERFACE_LIBS
     EXCLUDE REGEX ".*generator_py.*")

file(GLOB WEIGH_APP_INTERFACE_LIBS
    "${SSP_DIR}/ros2_models/lib/weigh_app_interfaces/lib*.so"
)

list(FILTER WEIGH_APP_INTERFACE_LIBS
     EXCLUDE REGEX ".*generator_py.*")



#
# LPS Pass Tracker
#
set(_lps_pass_tracker_dir
    "${SSP_DIR}/lps_pass_tracker"
)

foreach(_required_path
    "${SSP_DIR}/lps_common/include"
    "${SSP_DIR}/lps_app_common/include"
    "${_lps_pass_tracker_dir}/include"
    "${_lps_pass_tracker_dir}/src"
    "${TES_COMMON_DIR}/prod/common"
)
    if(NOT IS_DIRECTORY "${_required_path}")
        message(FATAL_ERROR
            "Required directory missing: ${_required_path}"
        )
    endif()
endforeach()

#
# Sources
#


file(GLOB app_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
)

file(GLOB lps_pass_tracker_sources CONFIGURE_DEPENDS
    "${_lps_pass_tracker_dir}/src/*.c"
)

add_executable(LpsSaJobMgrApp
    ${app_sources}
    ${lps_pass_tracker_sources}
)

#
# AIS modules
#
file(GLOB CORETECH_AIS_MODULES
    LIST_DIRECTORIES TRUE
    "${AIS_CORETECH_CONTENT}/ais_*"
)

#
# Includes
#
target_include_directories(LpsSaJobMgrApp PRIVATE

    ${ROS2_PACKAGE_INCLUDES}
    ${ROS2_MODELS_INCLUDES}
    ${BOOST_CPM_INCLUDE_DIR}

    "${SSP_DIR}/lps_common/include"
    "${SSP_DIR}/lps_app_common/include"

    "${_lps_pass_tracker_dir}/include"

    "${SSP_DIR}/lps_weighing/include"
    "${SSP_DIR}/lps_weighing/src"

    "${TES_COMMON_DIR}/prod/common"

    "${SSP_DIR}/eta-ais/prod/common"

    "${AIS_PC_SSP_CONTENT}/include/lib_a4/scl"
    "${AIS_PC_SSP_CONTENT}/include/lib_oel"
    "${AIS_PC_SSP_CONTENT}/include/lib_a4/hal"
    "${AIS_PC_SSP_CONTENT}/include/lib_scl_info"

    "${AIS_CORETECH_CONTENT}"
    "${AIS_CORETECH_CONTENT}/include"
    "${AIS_CORETECH_CONTENT}/generated"

    "${AIS_MC_CONTENT}/include"
    "${AIS_MC_CONTENT}/prod/common"
    "${AIS_MC_CONTENT}/prod/include"

    "${AIS_PC_CONTENT}/include"

    "${AIS_PLATFORM_COMMON_CONTENT}/include"

    ${CORETECH_AIS_MODULES}

    "${SSP_DIR}/CPM-Loader-ais/prod/common"

    "${SSP_DIR}/eta-ais/prod/coretech/include"

    "${SSP_DIR}/eta-ais/prod/machineCommon/content/include"

    "${SSP_DIR}/eta-ais/prod/platformCommon/content/include"

    "${SSP_DIR}/eta-ais/prod/machineCommon/content/prod/common/hub/lib_module"

    "${CMAKE_SOURCE_DIR}/include"
)

#
# Link directories
#
target_link_directories(LpsSaJobMgrApp PRIVATE

    "${SSP_DIR}/eta-ais/build-A7H4-adv/lib"

    "${SSP_DIR}/ros2_models/lib/cpm_common_interfaces"
    "${SSP_DIR}/ros2_models/lib/job_mgr_interfaces"
    "${SSP_DIR}/ros2_models/lib/weigh_app_interfaces"

    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/sdk/ais-sdk-aarch64-a/amd64/host/usr/aarch64-linux-gnu/sysroot/usr/lib"

    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/sdk/ais-sdk-aarch64-a/amd64/host/usr/aarch64-linux-gnu/sysroot/usr/lib/aarch64-linux-gnu"

    "${SSP_DIR}/eta-ais/build-A7H4-adv/ext/sdk/ais-sdk-aarch64-a/amd64/host/usr/aarch64-linux-gnu/sysroot/opt/cat/ais/lib"
)

target_link_libraries(LpsSaJobMgrApp PRIVATE
    #
    # HUB
    #
    hub_base
    hub_filesystem
    hub_timesync
    hub_csv
    hub_serialization
    hub_utility
    hub_logging
    hub_hash
    hub_parser
    hub_comms
    hub_compression
    hub_debuglog
    hub_debuglog_utility

    #
    # Logging (spdlog rotating file sink + RCLCPP_* bridge)
    #
    cpm_logging

    #
    # Third-party
    #
    ruby
    snappy
    lzma

    #
    # Entire ROS2 SDK
    #
    -Wl,--start-group
    ${ROS2_ALL_LIBS}
    -Wl,--end-group

    orocos-kdl
    urdfdom_model
    ###urdf_xml_parser

    #
    # Boost
    #
    Boost::filesystem
    Boost::serialization
    Boost::thread
    Boost::program_options
    Boost::system
    Boost::chrono
    Boost::date_time
    Boost::atomic

    #
    # Generated ROS2 interfaces
    #
    ${CPM_COMMON_INTERFACE_LIBS}
    ${JOB_MGR_INTERFACE_LIBS}
    ${WEIGH_APP_INTERFACE_LIBS}

    #
    # CPM libs (if defined)
    #
    ${CPM_LIBS}

    #
    # Runtime
    #
    pthread
    dl
    rt
    numa

    yaml-cpp
    tinyxml2
    lz4

    #
    # ROS2 core
    #
    rclcpp::rclcpp
    rosbag2_cpp::rosbag2_cpp
)

target_link_options(LpsSaJobMgrApp PRIVATE
    "-Wl,-rpath-link,${SSP_DIR}/eta-ais/build-A7H4-adv/lib"
    "-Wl,-rpath-link,${SSP_DIR}/eta-ais/build-A7H4-adv/ext/sdk/ais-sdk-aarch64-a/amd64/host/usr/aarch64-linux-gnu/sysroot/usr/lib/aarch64-linux-gnu"
    )

target_compile_definitions(LpsSaJobMgrApp PRIVATE
    RAPIDJSON_HAS_STDSTRING=1
    AIS_SERIALIZATION_INCLUDE_BOOST_ARCHIVE
)

#
# Compiler flags
#
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang"
   AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")

    target_compile_options(LpsSaJobMgrApp PRIVATE
        -fpermissive
        -Wno-unused-function
        -Wno-deprecated-declarations
    )

endif()


set_target_properties(LpsSaJobMgrApp PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY
        #"${CMAKE_BINARY_DIR}/build_${PLATFORM}/bin"
        "${SSP_DIR}/eta-ais/build-A7H4-adv/bin"
)

add_custom_command(TARGET LpsSaJobMgrApp POST_BUILD

    COMMAND ${CMAKE_COMMAND} -E make_directory
            "${CMAKE_BINARY_DIR}/build_${PLATFORM}/lib"

    # flock serializes copies into the shared lib dir across parallel targets
    COMMAND flock "${CMAKE_BINARY_DIR}/.runtime_lib_copy.lock" ${CMAKE_COMMAND} -E copy_directory
            "${CATE_ROS2_ROOT}/lib"
            "${CMAKE_BINARY_DIR}/build_${PLATFORM}/lib"
    
    # COMMAND ${CMAKE_COMMAND} -E copy_directory      
    #         "${SSP_DIR}/eta-ais/build-A7H4-adv/lib"
    #         "${CMAKE_BINARY_DIR}/build_${PLATFORM}/lib"
)
message(STATUS "Build configuration completed successfully!")

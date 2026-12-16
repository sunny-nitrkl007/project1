cmake_minimum_required(VERSION 3.16)

# cpm_logging: spdlog-backed rotating logger + RCLCPP_* bridge.
#
# Usage from an app:
#   if(NOT TARGET cpm_logging)
#       add_subdirectory("${SSP_DIR}/CPM-Loader-ais/prod/common/logging"
#                        "${CMAKE_BINARY_DIR}/cpm_logging")
#   endif()
#   target_link_libraries(<app> PRIVATE cpm_logging)
#
# Linking it defines CPM_SPDLOG_LOGGING for the app, which makes
# Ros2TaskWrapper::run() initialise the logger and install the bridge.
# Apps that do not link it keep the stock ROS2 logging.

if(TARGET cpm_logging)
    return()
endif()

if(NOT SSP_DIR AND DEFINED ENV{SSP_DIR})
    set(SSP_DIR "$ENV{SSP_DIR}")
endif()
if(NOT SSP_DIR)
    get_filename_component(SSP_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
endif()

# spdlog/fmt can be found through the Conan toolchain or the deployed packages.
set(CPM_DEPENDENCIES_DIR "${SSP_DIR}/dependencies" CACHE PATH "Deployed third-party packages")

file(GLOB _spdlog_root LIST_DIRECTORIES TRUE "${CPM_DEPENDENCIES_DIR}/spdlog_*")
file(GLOB _fmt_root    LIST_DIRECTORIES TRUE "${CPM_DEPENDENCIES_DIR}/fmt_*")

find_path(CPM_SPDLOG_INCLUDE_DIR spdlog/spdlog.h
    HINTS ${_spdlog_root} PATH_SUFFIXES include NO_CMAKE_FIND_ROOT_PATH)
find_path(CPM_FMT_INCLUDE_DIR fmt/format.h
    HINTS ${_fmt_root} PATH_SUFFIXES include NO_CMAKE_FIND_ROOT_PATH)
find_library(CPM_SPDLOG_LIBRARY NAMES spdlog
    HINTS ${_spdlog_root} PATH_SUFFIXES lib NO_CMAKE_FIND_ROOT_PATH)
find_library(CPM_FMT_LIBRARY NAMES fmt
    HINTS ${_fmt_root} PATH_SUFFIXES lib NO_CMAKE_FIND_ROOT_PATH)

foreach(_v CPM_SPDLOG_INCLUDE_DIR CPM_FMT_INCLUDE_DIR CPM_SPDLOG_LIBRARY CPM_FMT_LIBRARY)
    if(NOT ${_v})
        message(FATAL_ERROR "cpm_logging: ${_v} not found in CMake search paths or ${CPM_DEPENDENCIES_DIR}")
    endif()
endforeach()

find_package(rclcpp REQUIRED)

add_library(cpm_logging STATIC
    AppLogging.cpp
    Ros2LogBridge.cpp
)

target_compile_features(cpm_logging PUBLIC cxx_std_17)
target_compile_options(cpm_logging PRIVATE -Wall -Wextra -Werror)
set_target_properties(cpm_logging PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_include_directories(cpm_logging PUBLIC
    "${CMAKE_CURRENT_LIST_DIR}"
    "${CPM_SPDLOG_INCLUDE_DIR}"
    "${CPM_FMT_INCLUDE_DIR}"
)

# Must match how the vendored libspdlog.so was built (compiled lib, external fmt).
target_compile_definitions(cpm_logging PUBLIC
    SPDLOG_COMPILED_LIB
    SPDLOG_FMT_EXTERNAL
    CPM_SPDLOG_LOGGING=1
)

target_link_libraries(cpm_logging PUBLIC
    rclcpp::rclcpp
    "${CPM_SPDLOG_LIBRARY}"
    "${CPM_FMT_LIBRARY}"
    pthread
)

install(TARGETS cpm_logging ARCHIVE DESTINATION lib)

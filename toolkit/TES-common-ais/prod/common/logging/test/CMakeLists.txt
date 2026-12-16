# Host unit tests for cpm_logging. Include via CPM-Loader-ais/test (needs CpmTesting.cmake).
# spdlog/fmt are used header-only from the vendored dependencies: the deployed
# libspdlog.so there is aarch64 and cannot be linked on the host.

file(GLOB _spdlog_root LIST_DIRECTORIES TRUE "${SSP_DIR}/dependencies/spdlog_*")
file(GLOB _fmt_root    LIST_DIRECTORIES TRUE "${SSP_DIR}/dependencies/fmt_*")

find_path(CPM_HOST_SPDLOG_INCLUDE spdlog/spdlog.h
    HINTS ${_spdlog_root} PATH_SUFFIXES include)
find_path(CPM_HOST_FMT_INCLUDE fmt/format.h
    HINTS ${_fmt_root} PATH_SUFFIXES include)
if(NOT CPM_HOST_SPDLOG_INCLUDE OR NOT CPM_HOST_FMT_INCLUDE)
    message(FATAL_ERROR "cpm_logging tests: spdlog/fmt headers not found under ${SSP_DIR}/dependencies")
endif()

cpm_add_unit_test(
    NAME cpm_logging_tests
    COMPONENT logging
    SOURCES
        ${CMAKE_CURRENT_LIST_DIR}/../AppLogging.cpp
        ${CMAKE_CURRENT_LIST_DIR}/AppLoggingTest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/LogConfigTest.cpp
    INCLUDES ${CMAKE_CURRENT_LIST_DIR}/..
    SYSTEM_INCLUDES ${CPM_HOST_SPDLOG_INCLUDE} ${CPM_HOST_FMT_INCLUDE}
    DEFINITIONS SPDLOG_FMT_EXTERNAL FMT_HEADER_ONLY
)

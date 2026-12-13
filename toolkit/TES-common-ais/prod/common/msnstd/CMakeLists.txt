cmake_minimum_required(VERSION 3.16)
project(standalone_msn LANGUAGES CXX)

include(GNUInstallDirs)
include(CTest)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_path(LIBYAML_INCLUDE_DIR yaml.h)
find_library(LIBYAML_LIBRARY NAMES yaml)
if(NOT LIBYAML_INCLUDE_DIR OR NOT LIBYAML_LIBRARY)
    message(FATAL_ERROR "libyaml headers and library are required")
endif()

add_library(msnstd SHARED MachineSerialNumber.cpp)
set_target_properties(msnstd PROPERTIES INSTALL_RPATH "$ORIGIN")
target_include_directories(msnstd
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}> $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/standalone_msn>
    PRIVATE ${LIBYAML_INCLUDE_DIR})
target_link_libraries(msnstd PRIVATE ${LIBYAML_LIBRARY})

foreach(tool IN ITEMS MsnMachineNameResolver MsnScenarioResolver)
    add_executable(${tool} ${tool}.cpp Cli.cpp)
    target_link_libraries(${tool} PRIVATE msnstd ${LIBYAML_LIBRARY})
    set_target_properties(${tool} PROPERTIES INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
endforeach()

install(TARGETS msnstd MsnMachineNameResolver MsnScenarioResolver
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT standalone_msn
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT standalone_msn)
install(FILES MachineSerialNumber.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/standalone_msn
    COMPONENT standalone_msn)

option(INSTALL_LOADER_TABLE "Install the example loader ApplicationTable.yaml" OFF)
if(INSTALL_LOADER_TABLE)
    install(FILES config/ApplicationTable.yaml DESTINATION config COMPONENT standalone_msn)
endif()

# if(BUILD_TESTING)
#     add_executable(msn_tests tests/msn_tests.cpp)
#     target_link_libraries(msn_tests PRIVATE msnstd)
#     add_test(NAME msn_lookup COMMAND msn_tests ${CMAKE_CURRENT_SOURCE_DIR}/config/ApplicationTable.yaml)
#     add_test(NAME msn_cli COMMAND ${CMAKE_COMMAND}
#         -DNAME_TOOL=$<TARGET_FILE:MsnMachineNameResolver>
#         -DSCENARIO_TOOL=$<TARGET_FILE:MsnScenarioResolver>
#         -DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/cli-test
#         -DTABLE=${CMAKE_CURRENT_SOURCE_DIR}/config/ApplicationTable.yaml
#         -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tests.cmake)
# endif()

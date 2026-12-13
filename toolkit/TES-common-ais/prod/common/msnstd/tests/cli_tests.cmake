file(MAKE_DIRECTORY "${TEST_ROOT}/config")
configure_file("${TABLE}" "${TEST_ROOT}/config/ApplicationTable.yaml" COPYONLY)

function(check_cli tool msn expected)
    execute_process(COMMAND "${tool}" --msn "${msn}" --subsys "${TEST_ROOT}" --terse
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT status EQUAL 0 OR NOT output STREQUAL expected)
        message(FATAL_ERROR "${tool} ${msn}: status=${status}, output=[${output}], stderr=[${error}]")
    endif()
endfunction()

check_cli("${NAME_TOOL}" "CAT50700" "CAT_950_14A_STD")
check_cli("${SCENARIO_TOOL}" "CAT99999" "demo")
check_cli("${NAME_TOOL}" "CAT50799" "")
check_cli("${NAME_TOOL}" "invalid" "")
check_cli("${SCENARIO_TOOL}" "invalid" "production/Unknown")

file(WRITE "${TEST_ROOT}/config/ApplicationTable.yaml" "FileInfo: {version: 1}\nCAT: {\"01\": [\"00001\", \"00001\", \"Machine\", \"v1\", \"scenario\"]}\n")
file(WRITE "${TEST_ROOT}/variant" " v1\n")
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "APP_ETC_DIR=${TEST_ROOT}"
    "${SCENARIO_TOOL}" --msn CAT00001 --subsys "${TEST_ROOT}" --terse
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0 OR NOT output STREQUAL "scenario")
    message(FATAL_ERROR "variant CLI: status=${status}, output=[${output}], stderr=[${error}]")
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" -E env "APP_ETC_DIR=${TEST_ROOT}/missing"
    "${SCENARIO_TOOL}" --msn invalid --subsys "${TEST_ROOT}" --terse
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0 OR NOT output STREQUAL "production/Unknown" OR NOT error STREQUAL "")
    message(FATAL_ERROR "invalid variant MSN: status=${status}, output=[${output}], stderr=[${error}]")
endif()

file(WRITE "${TEST_ROOT}/config/ApplicationTable.yaml" "FileInfo: {version: 9}\n")
execute_process(COMMAND "${SCENARIO_TOOL}" --msn CAT00001 --subsys "${TEST_ROOT}" --terse
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0 OR NOT output STREQUAL "production/Unknown" OR error STREQUAL "")
    message(FATAL_ERROR "legacy error behavior: status=${status}, output=[${output}], stderr=[${error}]")
endif()

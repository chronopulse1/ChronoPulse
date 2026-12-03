cmake_minimum_required(VERSION 3.16)
include("${CMAKE_CURRENT_LIST_DIR}/../Packaging/ChronoPulseVersion.cmake")

# Invalid fixtures run in a child process because validation is deliberately
# fatal during normal application configuration.
if(DEFINED CHRONOPULSE_TEST_VERSION)
    chronopulse_parse_version("${CHRONOPULSE_TEST_VERSION}" numeric_version)
    return()
endif()

foreach(fixture "15.8p|15.8" "15.7.1|15.7.1" "15.8|15.8"
                "15.8.0p|15.8.0" "15.8.0.1|15.8.0.1" "15.8rc2|15.8")
    string(REPLACE "|" ";" parts "${fixture}")
    list(GET parts 0 display_version)
    list(GET parts 1 expected_numeric)
    chronopulse_parse_version("${display_version}" numeric_version)
    if(NOT "${numeric_version}" STREQUAL "${expected_numeric}")
        message(FATAL_ERROR "${display_version} parsed as '${numeric_version}'")
    endif()
endforeach()

foreach(display_version "15" "15.8.0.0.1" "v15.8p" "15.8 p" "15.8;bad"
                        "15.8-1" "15.8." "15..8" "15.8p.1")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DCHRONOPULSE_TEST_VERSION=${display_version}"
                -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE result
        OUTPUT_QUIET ERROR_QUIET)
    if("${result}" STREQUAL "0")
        message(FATAL_ERROR "Accepted invalid release label '${display_version}'")
    endif()
endforeach()
message(STATUS "VersionParsingTests: PASS")

# Checks the player's --mcp-port option through the real binary: port 0
# serves MCP on a free loopback port while the game runs and says which in
# the log, without also serving on standard input as --mcp does, and a
# value that is no port is refused with the usage line (exit 1). Talking
# over the port is engine_unit_mcp_socket's part.
#
# Inputs: PLAYER (the executable), SAMPLE (the sample project directory),
# SCRATCH (a directory this test may replace).

cmake_minimum_required(VERSION 3.28)

foreach(var PLAYER SAMPLE SCRATCH)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

file(REMOVE_RECURSE "${SCRATCH}")
file(MAKE_DIRECTORY "${SCRATCH}")

execute_process(
    COMMAND "${PLAYER}" --headless --max-frames 30 --mcp-port 0 "${SAMPLE}"
    WORKING_DIRECTORY "${SCRATCH}"
    RESULT_VARIABLE code
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    TIMEOUT 120)
if(NOT code STREQUAL "0")
    message(FATAL_ERROR "--mcp-port 0: exit ${code}:\n${out}\n${err}")
endif()
if(NOT "${out}${err}" MATCHES "serving MCP on 127\\.0\\.0\\.1:([0-9]+)")
    message(FATAL_ERROR "--mcp-port 0 named no port:\n${out}\n${err}")
endif()
if(CMAKE_MATCH_1 EQUAL 0)
    message(FATAL_ERROR "--mcp-port 0 reported port 0")
endif()
# --mcp-port is not --mcp: standard input stays the player's own, and the
# run ends on its frame budget, not on end of input.
if("${out}${err}" MATCHES "serving MCP on standard input")
    message(FATAL_ERROR "--mcp-port also served on stdio:\n${out}\n${err}")
endif()
message(STATUS "served on port ${CMAKE_MATCH_1}")

execute_process(
    COMMAND "${PLAYER}" --headless --mcp-port 70000 "${SAMPLE}"
    WORKING_DIRECTORY "${SCRATCH}"
    RESULT_VARIABLE code
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    TIMEOUT 120)
if(NOT code STREQUAL "1" OR
   NOT "${out}${err}" MATCHES "--mcp-port: the port must be a whole number")
    message(FATAL_ERROR "--mcp-port 70000: exit ${code}:\n${out}\n${err}")
endif()
message(STATUS "--mcp-port 70000 refused")

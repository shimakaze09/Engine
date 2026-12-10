# Drives the real engine_player over MCP's stdio transport, as an agent
# harness does (decision 0027): standard input carries newline-delimited
# JSON-RPC requests, and standard output must carry exactly one response
# line per request, in order, and nothing else, while log lines go to
# standard error. The session initializes, lists the tools, sets and reads
# a cvar back typed, and is refused an unknown tool; then standard input
# closes and the player stops by itself, exit 0, well before its frame
# limit.
#
# Inputs: PLAYER (the executable), SAMPLE (the sample project directory),
# SCRATCH (a directory this test may replace).

# A script run with -P starts with no policies set; IN_LIST needs 3.3's.
cmake_minimum_required(VERSION 3.28)

foreach(var PLAYER SAMPLE SCRATCH)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

file(REMOVE_RECURSE "${SCRATCH}")
file(MAKE_DIRECTORY "${SCRATCH}")

# One request per line. The notification between initialize and
# tools/list gets no response, so six lines in make five lines out.
set(requests "${SCRATCH}/requests.jsonl")
file(WRITE "${requests}"
    "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":"
    "{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
    "\"clientInfo\":{\"name\":\"ctest\",\"version\":\"1\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":"
    "{\"name\":\"set\",\"arguments\":{\"name\":\"sim.time_scale\","
    "\"value\":\"0.5\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":"
    "{\"name\":\"get\",\"arguments\":{\"name\":\"sim.time_scale\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\",\"params\":"
    "{\"name\":\"nope\"}}\n")

# The frame limit only bounds a broken run: a working one stops when its
# input closes, which the log line below proves.
execute_process(
    COMMAND "${PLAYER}" --mcp --headless --max-frames 100000 "${SAMPLE}"
    WORKING_DIRECTORY "${SCRATCH}"
    INPUT_FILE "${requests}"
    RESULT_VARIABLE code
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    TIMEOUT 240)
if(NOT code STREQUAL "0")
    message(FATAL_ERROR "exit ${code}, expected 0:\n${out}\n${err}")
endif()
if(NOT err MATCHES "standard input closed; the run stops")
    message(FATAL_ERROR "the player did not stop on end of input:\n${err}")
endif()

string(REGEX REPLACE "\r" "" out "${out}")
string(REGEX REPLACE "\n$" "" out "${out}")
string(REPLACE ";" "\\;" out "${out}")
string(REPLACE "\n" ";" lines "${out}")
list(LENGTH lines count)
if(NOT count EQUAL 5)
    message(FATAL_ERROR "${count} stdout lines, expected 5:\n${out}")
endif()

# Fails unless the response's member at the key path ARGN is `expected`.
function(expect_member line what expected)
    string(JSON actual ERROR_VARIABLE problem GET "${line}" ${ARGN})
    if(problem OR NOT actual STREQUAL "${expected}")
        message(FATAL_ERROR
            "${what}: ${ARGN} is '${actual}' (${problem}), expected "
            "'${expected}' in:\n${line}")
    endif()
endfunction()

set(index 0)
foreach(line IN LISTS lines)
    math(EXPR index "${index} + 1")
    expect_member("${line}" "response ${index}" "2.0" jsonrpc)
    expect_member("${line}" "response ${index}" "${index}" id)
endforeach()

list(GET lines 0 initialize)
expect_member("${initialize}" initialize "2025-06-18" result protocolVersion)
expect_member("${initialize}" initialize "engine" result serverInfo name)

# tools/list carries the built-in and scripting commands, described.
list(GET lines 1 tools_list)
string(JSON tool_count LENGTH "${tools_list}" result tools)
set(names "")
math(EXPR last "${tool_count} - 1")
foreach(i RANGE ${last})
    string(JSON name GET "${tools_list}" result tools ${i} name)
    list(APPEND names "${name}")
endforeach()
foreach(expected help set get spawn)
    if(NOT expected IN_LIST names)
        message(FATAL_ERROR "tools/list has no '${expected}': ${names}")
    endif()
endforeach()

list(GET lines 2 set_call)
expect_member("${set_call}" set OFF result isError)

# get returns the float cvar as a number, not as text.
list(GET lines 3 get_call)
expect_member("${get_call}" get OFF result isError)
string(JSON value_type TYPE "${get_call}" result structuredContent value)
string(JSON value GET "${get_call}" result structuredContent value)
if(NOT value_type STREQUAL "NUMBER" OR NOT value STREQUAL "0.5")
    message(FATAL_ERROR "get returned ${value_type} ${value}:\n${get_call}")
endif()

list(GET lines 4 unknown)
expect_member("${unknown}" "unknown tool" "-32602" error code)

message(STATUS "MCP session over stdio: 5 responses, then a clean stop")

# Lists a project's scenes through MCP, as an agent does (#1337, decision
# 0027): a headless engine_player on a copy of the sample answers scenes
# with every scene its island.project names, a line each in the
# document's order, the startup scene alone marked "(startup)", and
# returns how many there are.
#
# Inputs: PLAYER (the executable), SAMPLE_SOURCE (the sample's source
# tree, copied, never written), SCRATCH (a directory this test may
# replace).

cmake_minimum_required(VERSION 3.28)

foreach(var PLAYER SAMPLE_SOURCE SCRATCH)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

file(REMOVE_RECURSE "${SCRATCH}")
file(MAKE_DIRECTORY "${SCRATCH}")
set(game "${SCRATCH}/game")
file(COPY "${SAMPLE_SOURCE}/" DESTINATION "${game}")

# What the document says, read here rather than written into the test.
file(GLOB project_files "${game}/*.project")
list(LENGTH project_files project_count)
if(NOT project_count EQUAL 1)
    message(FATAL_ERROR "expected one .project in the sample: ${project_files}")
endif()
file(READ "${project_files}" document)
string(JSON scene_count LENGTH "${document}" scenes)
string(JSON startup GET "${document}" startupScene)
set(expected "")
math(EXPR last "${scene_count} - 1")
foreach(index RANGE 0 ${last})
    string(JSON scene GET "${document}" scenes ${index})
    if(scene STREQUAL startup)
        string(APPEND scene " (startup)")
    endif()
    if(index GREATER 0)
        string(APPEND expected "\n")
    endif()
    string(APPEND expected "${scene}")
endforeach()

string(CONCAT requests
    "{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"initialize\",\"params\":"
    "{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
    "\"clientInfo\":{\"name\":\"ctest\",\"version\":\"1\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":"
    "{\"name\":\"scenes\",\"arguments\":{}}}\n")
file(WRITE "${SCRATCH}/session.jsonl" "${requests}")
execute_process(
    COMMAND "${PLAYER}" --mcp --headless "${game}"
    WORKING_DIRECTORY "${SCRATCH}"
    INPUT_FILE "${SCRATCH}/session.jsonl"
    RESULT_VARIABLE code
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    TIMEOUT 240)
if(NOT code STREQUAL "0")
    message(FATAL_ERROR "the session failed (exit ${code}):\n${err}")
endif()
string(REGEX REPLACE "\r" "" out "${out}")
string(REGEX MATCH "\"id\":1,[^\n]*" line "${out}")
if(line STREQUAL "")
    message(FATAL_ERROR "no response to scenes:\n${out}")
endif()
string(JSON is_error GET "{${line}" result isError)
string(JSON text GET "{${line}" result content 0 text)
string(JSON value GET "{${line}" result structuredContent value)
if(is_error OR NOT value EQUAL scene_count OR NOT text STREQUAL expected)
    message(FATAL_ERROR
        "scenes returned ${value} and printed:\n${text}\nnot ${scene_count}:\n${expected}")
endif()
message(STATUS "scenes listed the project's ${scene_count} scenes in order")

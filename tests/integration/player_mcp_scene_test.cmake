# Builds a scene through MCP, as an agent authors one (decision 0027):
# against a headless engine_player on a copy of the sample, the session
# creates two entities with components in the scene file's own JSON, reads
# them back, saves the World as a scene, deletes one, opens the saved scene
# in place of the World, and reads both again. Each must come back exactly
# as it was read before the save -- the deleted one included, which only
# the opened file can have restored -- and the file must hold them. A
# deleted entity then reads as missing, and a refused entity_set leaves
# its entity as it was.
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

set(requests "")
set(next_id 1)
# A function, not a macro: a macro would expand `arguments` textually and
# unescape the JSON nested inside it a second time.
function(call name arguments)
    string(APPEND requests "{\"jsonrpc\":\"2.0\",\"id\":${next_id},"
        "\"method\":\"tools/call\",\"params\":{\"name\":\"${name}\","
        "\"arguments\":{${arguments}}}}\n")
    math(EXPR next_id "${next_id} + 1")
    set(requests "${requests}" PARENT_SCOPE)
    set(next_id ${next_id} PARENT_SCOPE)
endfunction()

string(APPEND requests
    "{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"initialize\",\"params\":"
    "{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
    "\"clientInfo\":{\"name\":\"ctest\",\"version\":\"1\"}}}\n")
# 1, 2: create; the components are JSON inside a JSON string.
call(entity_create "\"components\":\"{\\\"name\\\":\\\"Alpha\\\",\\\"Transform\\\":{\\\"position\\\":[1.5,2,-3],\\\"rotation\\\":[0,0,0,1],\\\"scale\\\":[2,2,2]}}\"")
call(entity_create "\"components\":\"{\\\"name\\\":\\\"Beta\\\",\\\"Transform\\\":{\\\"position\\\":[-4,0.25,8]}}\"")
file(WRITE "${SCRATCH}/create.jsonl" "${requests}")

execute_process(
    COMMAND "${PLAYER}" --mcp --headless "${game}"
    WORKING_DIRECTORY "${SCRATCH}"
    INPUT_FILE "${SCRATCH}/create.jsonl"
    RESULT_VARIABLE code
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    TIMEOUT 240)
if(NOT code STREQUAL "0" OR out MATCHES "\"isError\":true")
    message(FATAL_ERROR "the create session failed (exit ${code}):\n${out}")
endif()
string(REGEX MATCH "\"id\":1,[^\n]*" alpha_line "${out}")
string(REGEX MATCH "\"id\":2,[^\n]*" beta_line "${out}")
string(JSON alpha GET "{${alpha_line}" result structuredContent value)
string(JSON beta GET "{${beta_line}" result structuredContent value)
message(STATUS "created Alpha as ${alpha} and Beta as ${beta}")

# The whole session, now that the ids are known: read both, save, open
# the saved scene, read both again, delete one, list.
set(requests "")
set(next_id 1)
string(APPEND requests
    "{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"initialize\",\"params\":"
    "{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
    "\"clientInfo\":{\"name\":\"ctest\",\"version\":\"1\"}}}\n")
call(entity_create "\"components\":\"{\\\"name\\\":\\\"Alpha\\\",\\\"Transform\\\":{\\\"position\\\":[1.5,2,-3],\\\"rotation\\\":[0,0,0,1],\\\"scale\\\":[2,2,2]}}\"")
call(entity_create "\"components\":\"{\\\"name\\\":\\\"Beta\\\",\\\"Transform\\\":{\\\"position\\\":[-4,0.25,8]}}\"")
call(entity_get "\"id\":${alpha}")                       # 3
call(entity_get "\"id\":${beta}")                        # 4
call(scene_save "\"path\":\"assets/agent_built.scene\"")  # 5
call(entity_delete "\"id\":${beta}")                     # 6
call(scene_open "\"path\":\"assets/agent_built.scene\"")  # 7
call(entity_get "\"id\":${alpha}")                       # 8
call(entity_get "\"id\":${beta}")                        # 9: back from the file
call(entity_delete "\"id\":${beta}")                     # 10
call(entity_get "\"id\":${beta}")                        # 11: refused
call(entity_set "\"id\":${alpha},\"components\":\"{\\\"nope\\\":1}\"")  # 12: refused
call(entity_get "\"id\":${alpha}")                       # 13: unchanged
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

# The text a response printed, and whether it was an error.
function(response id out_text out_error)
    string(REGEX MATCH "\"id\":${id},[^\n]*" line "${out}")
    if(line STREQUAL "")
        message(FATAL_ERROR "no response ${id}:\n${out}")
    endif()
    string(JSON text GET "{${line}" result content 0 text)
    string(JSON is_error GET "{${line}" result isError)
    set(${out_text} "${text}" PARENT_SCOPE)
    set(${out_error} "${is_error}" PARENT_SCOPE)
endfunction()

foreach(id 1 2 3 4 5 6 7 8 9 10 13)
    response(${id} text is_error)
    if(is_error)
        message(FATAL_ERROR "call ${id} failed: ${text}")
    endif()
endforeach()
foreach(id 11 12)
    response(${id} text is_error)
    if(NOT is_error)
        message(FATAL_ERROR "call ${id} should have been refused: ${text}")
    endif()
endforeach()

response(3 alpha_before e)
response(4 beta_before e)
response(8 alpha_after e)
response(9 beta_after e)
response(13 alpha_unchanged e)
if(NOT alpha_before MATCHES "\"name\":\"Alpha\"" OR
   NOT alpha_before MATCHES "\"position\":\\[1.5,2,-3\\]")
    message(FATAL_ERROR "Alpha did not take its components: ${alpha_before}")
endif()
if(NOT alpha_after STREQUAL alpha_before OR NOT beta_after STREQUAL beta_before)
    message(FATAL_ERROR "the reopened scene differs:\n"
        "before: ${alpha_before}\n        ${beta_before}\n"
        "after:  ${alpha_after}\n        ${beta_after}")
endif()
if(NOT alpha_unchanged STREQUAL alpha_before)
    message(FATAL_ERROR "a refused entity_set changed the entity: "
        "${alpha_unchanged}")
endif()

set(saved "${game}/assets/agent_built.scene")
if(NOT EXISTS "${saved}")
    message(FATAL_ERROR "scene_save wrote no ${saved}")
endif()
file(READ "${saved}" scene)
if(NOT scene MATCHES "Alpha" OR NOT scene MATCHES "Beta")
    message(FATAL_ERROR "the saved scene lacks the entities:\n${scene}")
endif()
message(STATUS "built, saved and reopened: ${alpha_after}")

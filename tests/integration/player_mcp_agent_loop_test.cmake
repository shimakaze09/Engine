# Runs an agent's edit-play-check loop through MCP (decision 0027, #1286):
# against a headless engine_player on a copy of the sample, whose
# simulation only `step` advances, the session creates a dynamic body above
# the ground and saves the scene, steps, and reads the body's position and
# the World's hash. It then opens the saved scene and does the same again,
# which must reproduce both exactly; and opens it once more, moves the body
# higher with entity_set, and steps again, which must end on another hash
# with the body higher than before: the edit reached the simulation.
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

set(initialize
    "{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"initialize\",\"params\":"
    "{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
    "\"clientInfo\":{\"name\":\"ctest\",\"version\":\"1\"}}}\n")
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

# Runs `requests` in a fresh headless player and sets `${out_var}` to its
# standard output, failing the test on a nonzero exit.
function(run_session name out_var)
    file(WRITE "${SCRATCH}/${name}.jsonl" "${initialize}${requests}")
    execute_process(
        COMMAND "${PLAYER}" --mcp --headless "${game}"
        WORKING_DIRECTORY "${SCRATCH}"
        INPUT_FILE "${SCRATCH}/${name}.jsonl"
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 300)
    if(NOT code STREQUAL "0")
        message(FATAL_ERROR "the ${name} session failed (exit ${code}):\n${err}")
    endif()
    string(REGEX REPLACE "\r" "" out "${out}")
    set(${out_var} "${out}" PARENT_SCOPE)
endfunction()

# The text response `id` printed; fails the test when it is an error.
function(response out id out_text)
    string(REGEX MATCH "\"id\":${id},[^\n]*" line "${out}")
    if(line STREQUAL "")
        message(FATAL_ERROR "no response ${id}:\n${out}")
    endif()
    string(JSON text GET "{${line}" result content 0 text)
    string(JSON is_error GET "{${line}" result isError)
    if(is_error)
        message(FATAL_ERROR "call ${id} failed: ${text}")
    endif()
    set(${out_text} "${text}" PARENT_SCOPE)
endfunction()

# The World::state_hash a `hash` response carries, without the text's
# tick prefix, which counts every step the process has taken.
function(state_hash out id out_hash)
    string(REGEX MATCH "\"id\":${id},[^\n]*" line "${out}")
    string(JSON value GET "{${line}" result structuredContent value)
    set(${out_hash} "${value}" PARENT_SCOPE)
endfunction()

# The height (position y) an entity_get response reports.
function(height text out_y)
    string(REGEX MATCH "\"position\":\\[[^],]+,([^],]+)," match "${text}")
    if(match STREQUAL "")
        message(FATAL_ERROR "no position in: ${text}")
    endif()
    set(${out_y} "${CMAKE_MATCH_1}" PARENT_SCOPE)
endfunction()

# The body: free-falling, no collider, so its path depends on nothing but
# its start and the fixed steps taken.
set(body "\"components\":\"{\\\"name\\\":\\\"Probe\\\",\\\"Transform\\\":{\\\"position\\\":[0,10,0]},\\\"RigidBody\\\":{\\\"inverseMass\\\":1,\\\"gravityScale\\\":1}}\"")
set(steps 30)

# The first session learns the id the body is created with; the second,
# a fresh process from the same project, creates it again with that id.
set(requests "")
set(next_id 1)
call(entity_create "${body}")
run_session(create out)
string(REGEX MATCH "\"id\":1,[^\n]*" create_line "${out}")
string(JSON probe GET "{${create_line}" result structuredContent value)
message(STATUS "created the body as ${probe}")

set(requests "")
set(next_id 1)
call(entity_create "${body}")                                      # 1
call(scene_save "\"path\":\"assets/agent_loop.scene\"")             # 2
call(step "\"count\":${steps}")                                     # 3
call(entity_get "\"id\":${probe}")                                  # 4
call(hash "")                                                       # 5
call(scene_open "\"path\":\"assets/agent_loop.scene\"")             # 6
call(step "\"count\":${steps}")                                     # 7
call(entity_get "\"id\":${probe}")                                  # 8
call(hash "")                                                       # 9
call(scene_open "\"path\":\"assets/agent_loop.scene\"")             # 10
call(entity_set "\"id\":${probe},\"components\":\"{\\\"Transform\\\":{\\\"position\\\":[0,20,0]}}\"")  # 11
call(step "\"count\":${steps}")                                     # 12
call(entity_get "\"id\":${probe}")                                  # 13
call(hash "")                                                       # 14
run_session(loop out)
foreach(id 1 2 3 5 6 7 9 10 11 12 14)
    response("${out}" ${id} ignored)
endforeach()
response("${out}" 4 first_body)
state_hash("${out}" 5 first_hash)
response("${out}" 8 repeat_body)
state_hash("${out}" 9 repeat_hash)
response("${out}" 13 edited_body)
state_hash("${out}" 14 edited_hash)
height("${first_body}" first_y)
height("${edited_body}" edited_y)
message(STATUS "first: y=${first_y} hash=${first_hash}; "
    "edited: y=${edited_y} hash=${edited_hash}")

if(NOT first_y LESS 10)
    message(FATAL_ERROR "the body did not fall in ${steps} steps: ${first_body}")
endif()
if(NOT repeat_body STREQUAL first_body OR NOT repeat_hash STREQUAL first_hash)
    message(FATAL_ERROR "reopening the saved scene and stepping again did "
        "not reproduce the run:\n"
        "first:  ${first_body} ${first_hash}\n"
        "repeat: ${repeat_body} ${repeat_hash}")
endif()
if(edited_hash STREQUAL first_hash OR NOT edited_y GREATER first_y)
    message(FATAL_ERROR "the edit did not reach the simulation:\n"
        "first:  ${first_body} ${first_hash}\n"
        "edited: ${edited_body} ${edited_hash}")
endif()
message(STATUS "an edit changed the run, and the same run repeated exactly")

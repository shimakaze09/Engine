# Plays the sample's coin run through MCP, as an agent checks its own
# change (decision 0027): engine_player --mcp --headless starts with the
# simulation held, and the agent advances it only with step, holding the
# route's keys through the production input path, then reads hash. Two
# runs of the same calls, each from a fresh process and a fresh save
# profile, must collect every coin, announce the win once, and end on the
# same tick and World::state_hash. The route is the acceptance test's
# (coin_run_acceptance_test.cpp), counted in steps from tick 0.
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

# The sample, starting on the coin run instead of its empty main scene.
set(game "${SCRATCH}/game")
file(COPY "${SAMPLE_SOURCE}/" DESTINATION "${game}")
file(READ "${game}/island.project" project)
string(REPLACE "\"startupScene\": \"assets/main.scene\""
    "\"startupScene\": \"assets/coin_run.scene\"" project "${project}")
if(NOT project MATCHES "assets/coin_run.scene\"[^\n]*\n[^\n]*mainScript")
    message(FATAL_ERROR "the startup scene was not replaced:\n${project}")
endif()
file(WRITE "${game}/island.project" "${project}")

# The requests: initialize, then the route as steps, then hash.
set(requests "")
set(next_id 1)
set(played 0)
macro(request body)
    string(APPEND requests
        "{\"jsonrpc\":\"2.0\",\"id\":${next_id},${body}}\n")
    math(EXPR next_id "${next_id} + 1")
endmacro()
macro(step count keys)
    request("\"method\":\"tools/call\",\"params\":{\"name\":\"step\",\"arguments\":{\"count\":${count},\"keys\":\"${keys}\"}}")
    math(EXPR played "${played} + ${count}")
endmacro()
# Holds `key` for `count` steps, then lets one step pass with it up.
macro(run key count)
    step(${count} "${key}")
    step(1 "")
endmacro()
# Waits until the moving platform's 240-step cycle reaches `phase`.
macro(wait_for_phase phase)
    math(EXPR wait "(${phase} - ${played} % 240 + 240) % 240")
    if(wait GREATER 0)
        step(${wait} "")
    endif()
endmacro()

request("\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"ctest\",\"version\":\"1\"}}")
string(APPEND requests
    "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n")
step(30 "")                         # settle onto the ground
run(W 27)                           # Coin1
run(A 40)
run(W 27)                           # Coin2
run(A 27)
run(W 40)                           # Coin3
run(D 40)
run(W 27)                           # Coin4
run(D 67)
run(S 13)                           # Coin5
run(S 40)
run(D 33)                           # Coin6
run(D 28)                           # to the edge, past the falling rock
wait_for_phase(225)                 # board as the platform reaches us
run(D 19)
wait_for_phase(120)                 # ride to the far end
run(D 23)
run(D 11)
run(S 20)                           # Coin7
run(D 13)
run(W 40)                           # Coin8
run(S 13)                           # the flag
step(30 "")
set(hash_id ${next_id})
request("\"method\":\"tools/call\",\"params\":{\"name\":\"hash\"}")
file(WRITE "${SCRATCH}/requests.jsonl" "${requests}")

# Plays the route in a fresh process and profile; sets `${out_hash}` to
# the hash the run ended on.
function(play_route name out_hash)
    set(profile "${SCRATCH}/${name}-profile")
    file(REMOVE_RECURSE "${profile}")
    file(MAKE_DIRECTORY "${profile}")
    # engine.save_data writes the best time under the per-user directory;
    # each run gets its own, so neither reads the other's.
    set(ENV{XDG_DATA_HOME} "${profile}")
    set(ENV{HOME} "${profile}")
    set(ENV{APPDATA} "${profile}")
    execute_process(
        COMMAND "${PLAYER}" --mcp --headless "${game}"
        WORKING_DIRECTORY "${SCRATCH}"
        INPUT_FILE "${SCRATCH}/requests.jsonl"
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 600)
    if(NOT code STREQUAL "0")
        message(FATAL_ERROR "${name}: exit ${code}:\n${err}")
    endif()
    string(REGEX MATCHALL "YOU WIN!" wins "${err}")
    list(LENGTH wins win_count)
    if(NOT win_count EQUAL 1)
        message(FATAL_ERROR
            "${name}: the win was announced ${win_count} times:\n${err}")
    endif()
    if(err MATCHES "lua error")
        message(FATAL_ERROR "${name}: a script failed:\n${err}")
    endif()
    string(REGEX REPLACE "\r" "" out "${out}")
    string(REGEX MATCH "{\"jsonrpc\":\"2.0\",\"id\":${hash_id},[^\n]*" line
        "${out}")
    string(JSON is_error ERROR_VARIABLE problem GET "${line}" result isError)
    if(problem OR is_error)
        message(FATAL_ERROR "${name}: no hash (${problem}):\n${out}")
    endif()
    string(JSON text GET "${line}" result content 0 text)
    message(STATUS "${name}: ${text}")
    set(${out_hash} "${text}" PARENT_SCOPE)
endfunction()

play_route(first first_hash)
play_route(second second_hash)
if(NOT first_hash MATCHES "^tick ${played}: [0-9a-f]+$")
    message(FATAL_ERROR
        "the route ended on '${first_hash}', expected tick ${played}")
endif()
if(NOT first_hash STREQUAL second_hash)
    message(FATAL_ERROR
        "two plays of the same calls disagree: '${first_hash}' then "
        "'${second_hash}'")
endif()
message(STATUS "coin run through MCP: ${first_hash}, twice")

# Plays the sample's coin run through MCP, as an agent checks its own
# change (decision 0027): engine_player --mcp --headless starts with the
# simulation held, and the agent advances it only with step, holding the
# route's keys through the production input path, then reads hash. Two
# runs of the same calls, each from a fresh process and a fresh save
# profile, must collect every coin, announce the win once, and end on the
# same tick and World::state_hash. The route is the acceptance test's
# (coin_run_acceptance_test.cpp), counted in steps from tick 0.
#
# Then the route is recorded (record ... record_stop) and the recording
# replayed in a fresh run with plain steps, no keys: the replay must win
# the same way, end on the same hash, and replay_report must find every
# compared checkpoint equal. An input log replays what each fixed step
# read, and the sample's player reads its keys once a frame (#1333), so
# these two runs play a copy whose player reads them in on_fixed_tick.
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

# The same game with the player reading its keys once a step (#1333).
set(per_step "${SCRATCH}/per_step")
file(COPY "${game}/" DESTINATION "${per_step}")
set(player_script "${per_step}/assets/scripts/island_player.lua")
file(READ "${player_script}" script)
string(REPLACE "function M.on_tick(self, dt)" "function M.on_fixed_tick(self, dt)"
    per_step_script "${script}")
if(per_step_script STREQUAL script)
    message(FATAL_ERROR "the player's on_tick was not found to move")
endif()
file(WRITE "${player_script}" "${per_step_script}")

# The route as steps. Each request macro appends to `requests`.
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
set(session_start "${requests}")
set(route_start ${next_id})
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
string(LENGTH "${session_start}" start_length)
string(SUBSTRING "${requests}" ${start_length} -1 route)

# The plain play: the route, then hash.
set(hash_id ${next_id})
request("\"method\":\"tools/call\",\"params\":{\"name\":\"hash\"}")
file(WRITE "${SCRATCH}/play.jsonl" "${requests}")

# The recorded play: record before the first step, record_stop after the
# last. Ids past the route continue from hash_id.
macro(call name arguments)
    request("\"method\":\"tools/call\",\"params\":{\"name\":\"${name}\",\"arguments\":{${arguments}}}")
endmacro()
set(next_id ${hash_id})
set(requests "")
call(record "\"path\":\"coin_run.demo\"")
set(record_call "${requests}")
set(requests "")
call(record_stop "")
call(hash "")
file(WRITE "${SCRATCH}/record.jsonl"
    "${session_start}${record_call}${route}${requests}")
math(EXPR record_hash_id "${next_id} - 1")

# The replay: replay, then the route's step count with no keys.
set(requests "")
call(replay "\"path\":\"coin_run.demo\"")
call(step "\"count\":${played}")
set(report_id ${next_id})
call(replay_report "")
set(replay_hash_id ${next_id})
call(hash "")
file(WRITE "${SCRATCH}/replay.jsonl" "${session_start}${requests}")

# Runs `requests_file` in a fresh process and profile; sets `${out_hash}`
# to the text of response `hash_response_id`, the hash the run ended on.
function(play_route name game_dir requests_file hash_response_id out_hash)
    set(profile "${SCRATCH}/${name}-profile")
    file(REMOVE_RECURSE "${profile}")
    file(MAKE_DIRECTORY "${profile}")
    # engine.save_data writes the best time under the per-user directory;
    # each run gets its own, so neither reads the other's.
    set(ENV{XDG_DATA_HOME} "${profile}")
    set(ENV{HOME} "${profile}")
    set(ENV{APPDATA} "${profile}")
    execute_process(
        COMMAND "${PLAYER}" --mcp --headless "${game_dir}"
        WORKING_DIRECTORY "${SCRATCH}"
        INPUT_FILE "${requests_file}"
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
    if(out MATCHES "\"isError\":true")
        message(FATAL_ERROR "${name}: a call failed:\n${out}")
    endif()
    string(REGEX MATCH
        "{\"jsonrpc\":\"2.0\",\"id\":${hash_response_id},[^\n]*" line
        "${out}")
    string(JSON is_error ERROR_VARIABLE problem GET "${line}" result isError)
    if(problem OR is_error)
        message(FATAL_ERROR "${name}: no hash (${problem}):\n${out}")
    endif()
    string(JSON text GET "${line}" result content 0 text)
    message(STATUS "${name}: ${text}")
    set(${out_hash} "${text}" PARENT_SCOPE)
    set(last_output "${out}" PARENT_SCOPE)
endfunction()

play_route(first "${game}" "${SCRATCH}/play.jsonl" ${hash_id} first_hash)
play_route(second "${game}" "${SCRATCH}/play.jsonl" ${hash_id} second_hash)
play_route(recorded "${per_step}" "${SCRATCH}/record.jsonl" ${record_hash_id}
    recorded_hash)
if(NOT EXISTS "${SCRATCH}/coin_run.demo" OR
   NOT EXISTS "${SCRATCH}/coin_run.input")
    message(FATAL_ERROR "the recorded play left no recording")
endif()
play_route(replayed "${per_step}" "${SCRATCH}/replay.jsonl" ${replay_hash_id}
    replay_hash)
string(REGEX MATCH "{\"jsonrpc\":\"2.0\",\"id\":${report_id},[^\n]*"
    report "${last_output}")
string(JSON matched ERROR_VARIABLE problem GET "${report}" result
    structuredContent value)
string(JSON report_text GET "${report}" result content 0 text)
if(problem OR NOT matched)
    message(FATAL_ERROR "the replay did not match its recording: "
        "${report_text} (${problem})")
endif()
message(STATUS "replay: ${report_text}")
if(NOT replay_hash STREQUAL recorded_hash)
    message(FATAL_ERROR
        "the replay ended on '${replay_hash}', the recording on "
        "'${recorded_hash}'")
endif()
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

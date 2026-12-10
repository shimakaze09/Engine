# Drives engine_mcp, the relay an agent harness starts (#1327), through
# the real binaries:
# - attach: a player serving on a free loopback port names it in its
#   per-user port file; the relay finds it there and forwards initialize,
#   tools/list, a cvar set and its read-back, answers an over-long line
#   with a parse error itself, and a final quit with no newline after it
#   ends the player;
# - time limit: a call the engine holds past --call-timeout gets the
#   relay's -32001 error naming the limit instead of a wait, the relay
#   still exits 0 once its input closes, and the player stays up to the
#   end of its frame budget;
# - none serving: with no port file the relay runs a headless player
#   beside it in its place and the session is answered as over stdio.
# Each case has a profile of its own, so the port files never meet.
#
# With EDITOR set, it runs one case instead: the relay attaches to the
# editor (engine_editor_app --mcp-port 0), sets a cvar and reads it back,
# and quit is refused there, since the editor quits through its own
# unsaved-changes check.
#
# Inputs: RELAY, PLAYER, SAMPLE, SCRATCH; EDITOR (optional).

cmake_minimum_required(VERSION 3.28)

foreach(var RELAY PLAYER SAMPLE SCRATCH)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

file(REMOVE_RECURSE "${SCRATCH}")
file(MAKE_DIRECTORY "${SCRATCH}")

set(initialize "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\"}}\n")

# Points the per-user data directory at `name`'s own profile, whose path
# goes in `${out}`: XDG_DATA_HOME on Linux, HOME on macOS, APPDATA on
# Windows all lead there.
function(use_profile name out)
    set(profile "${SCRATCH}/${name}-profile")
    file(MAKE_DIRECTORY "${profile}")
    set(ENV{XDG_DATA_HOME} "${profile}")
    set(ENV{HOME} "${profile}")
    set(ENV{APPDATA} "${profile}")
    set(${out} "${profile}" PARENT_SCOPE)
endfunction()

# Runs a player (or, with `engine` set to the editor, the editor) serving
# on a free port beside the relay driver; sets player_out and player_code.
function(run_attached name frames relay_args requests)
    if(NOT DEFINED engine)
        set(engine "${PLAYER}" --headless)
    endif()
    use_profile(${name} profile)
    file(WRITE "${SCRATCH}/${name}.jsonl" "${requests}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DRELAY=${RELAY}"
            "-DPROFILE=${profile}"
            "-DREQUESTS=${SCRATCH}/${name}.jsonl"
            "-DRESPONSES=${SCRATCH}/${name}.out"
            "-DRELAY_ARGS=${relay_args}"
            -P "${CMAKE_CURRENT_LIST_DIR}/mcp_relay_driver.cmake"
        COMMAND ${engine} --mcp-port 0 --max-frames ${frames} "${SAMPLE}"
        WORKING_DIRECTORY "${SCRATCH}"
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        RESULTS_VARIABLE codes
        TIMEOUT 300)
    list(GET codes 1 player)
    set(player_out "${out}${err}" PARENT_SCOPE)
    set(player_code "${player}" PARENT_SCOPE)
endfunction()

# Fails unless response `id` in `file` is a result (or, with `error`, an
# error with that code; with `any`, either).
function(expect_response file id error)
    file(STRINGS "${file}" lines)
    foreach(line IN LISTS lines)
        string(JSON got ERROR_VARIABLE problem GET "${line}" id)
        if(NOT problem AND got STREQUAL "${id}")
            if(error STREQUAL "any")
                return()
            elseif(error STREQUAL "")
                # A result, and not one a tool marked as failed.
                string(JSON result ERROR_VARIABLE problem GET "${line}" result)
                string(JSON failed ERROR_VARIABLE no_flag GET "${line}" result isError)
                if(problem OR (NOT no_flag AND failed))
                    message(FATAL_ERROR "response ${id} failed: ${line}")
                endif()
            else()
                string(JSON code GET "${line}" error code)
                if(NOT code EQUAL ${error})
                    message(FATAL_ERROR "response ${id}: ${line}")
                endif()
            endif()
            return()
        endif()
    endforeach()
    message(FATAL_ERROR "no response ${id} in ${file}")
endfunction()

if(DEFINED EDITOR)
    # A Linux runner with neither an X nor a Wayland display cannot open
    # the editor's window; CI runs this case under its virtual display.
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND
       "$ENV{DISPLAY}" STREQUAL "" AND "$ENV{WAYLAND_DISPLAY}" STREQUAL "")
        message(STATUS "SKIPPED: no X or Wayland display for the editor's "
            "window")
        return()
    endif()
    set(ENV{ENGINE_CVAR_r_max_fps} 30)
    set(engine "${EDITOR}")
    run_attached(editor 300 ""
        "${initialize}{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"set\",\"arguments\":{\"name\":\"sim.time_scale\",\"value\":\"0.5\"}}}\n{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"get\",\"arguments\":{\"name\":\"sim.time_scale\"}}}\n{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"quit\"}}\n")
    file(READ "${SCRATCH}/editor.out.code" relay_code)
    if(NOT relay_code STREQUAL "0" OR NOT player_code STREQUAL "0")
        message(FATAL_ERROR "editor: relay exit ${relay_code}, editor exit "
            "${player_code}:\n${player_out}")
    endif()
    expect_response("${SCRATCH}/editor.out" 2 "")
    file(READ "${SCRATCH}/editor.out" responses)
    if(NOT responses MATCHES "\"id\":3,[^\n]*\"structuredContent\":{\"value\":0\\.5}" OR
       NOT responses MATCHES "\"id\":4,[^\n]*\"isError\":true")
        message(FATAL_ERROR "editor: the cvar or the refused quit is "
            "wrong:\n${responses}")
    endif()
    message(STATUS "editor: the relay reached the editor; quit was refused")
    return()
endif()

# Attach: list the tools, set a cvar and read it back, send a line longer
# than any message, then quit, with no newline after it, ends the player
# long before its frame budget.
string(REPEAT "x" 70000 too_long)
run_attached(attach 100000 ""
    "${initialize}{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"set\",\"arguments\":{\"name\":\"sim.time_scale\",\"value\":\"0.25\"}}}\n{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"get\",\"arguments\":{\"name\":\"sim.time_scale\"}}}\n${too_long}\n{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\",\"params\":{\"name\":\"quit\"}}")
file(READ "${SCRATCH}/attach.out.code" relay_code)
if(NOT relay_code STREQUAL "0" OR NOT player_code STREQUAL "0")
    message(FATAL_ERROR "attach: relay exit ${relay_code}, player exit "
        "${player_code}:\n${player_out}")
endif()
foreach(id 1 2 3 4 5)
    expect_response("${SCRATCH}/attach.out" ${id} "")
endforeach()
file(READ "${SCRATCH}/attach.out" responses)
if(NOT responses MATCHES "\"name\":\"step\"" OR
   NOT responses MATCHES "\"id\":4,[^\n]*\"structuredContent\":{\"value\":0\\.25}" OR
   NOT responses MATCHES "\"id\":null,\"error\":{\"code\":-32700")
    message(FATAL_ERROR "attach: tools/list, the cvar read back or the "
        "over-long line's parse error is wrong:\n${responses}")
endif()
if(NOT player_out MATCHES "an MCP client connected" OR
   NOT player_out MATCHES "an agent asked the player to stop")
    message(FATAL_ERROR "attach: the player did not serve the relay or "
        "stop:\n${player_out}")
endif()
message(STATUS "attach: the relay reached the running player and quit it")

# A million steps hold the next call far past a one-second limit. The
# player is capped at 30 frames a second, so its 300-frame budget outlasts
# that limit tenfold: the call must meet the limit, not the player's end.
set(ENV{ENGINE_CVAR_r_max_fps} 30)
run_attached(timeout 300 "--call-timeout 1"
    "${initialize}{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"step\",\"arguments\":{\"count\":1000000}}}\n{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"hash\"}}\n")
file(READ "${SCRATCH}/timeout.out.code" relay_code)
if(NOT relay_code STREQUAL "0")
    message(FATAL_ERROR "timeout: relay exit ${relay_code}")
endif()
# The step is delivered whether or not its own answer beats the limit,
# which on a loaded machine it may not: the contract is the held call's
# error, so the step's answer may be its result or that same error.
expect_response("${SCRATCH}/timeout.out" 2 any)
expect_response("${SCRATCH}/timeout.out" 3 -32001)
file(READ "${SCRATCH}/timeout.out" responses)
if(NOT responses MATCHES "\"id\":3,[^\n]*1-second call time limit")
    message(FATAL_ERROR "timeout: the error does not name the limit:\n"
        "${responses}")
endif()
# The engine stays up: the player runs out its frame budget and exits
# cleanly after the relay gave up on the call.
if(NOT player_code STREQUAL "0")
    message(FATAL_ERROR "timeout: the player exited ${player_code}:\n"
        "${player_out}")
endif()
unset(ENV{ENGINE_CVAR_r_max_fps})
message(STATUS "timeout: the held call got the relay's time-limit error")

# No engine serving: the relay runs a headless player in its place.
use_profile(alone profile)
file(WRITE "${SCRATCH}/alone.jsonl"
    "${initialize}{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"hash\"}}\n")
execute_process(
    COMMAND "${RELAY}" "${SAMPLE}"
    WORKING_DIRECTORY "${SCRATCH}"
    INPUT_FILE "${SCRATCH}/alone.jsonl"
    OUTPUT_FILE "${SCRATCH}/alone.out"
    ERROR_VARIABLE err
    RESULT_VARIABLE code
    TIMEOUT 120)
if(NOT code STREQUAL "0")
    message(FATAL_ERROR "alone: exit ${code}:\n${err}")
endif()
expect_response("${SCRATCH}/alone.out" 1 "")
expect_response("${SCRATCH}/alone.out" 2 "")
message(STATUS "alone: the relay ran a headless player in its place")

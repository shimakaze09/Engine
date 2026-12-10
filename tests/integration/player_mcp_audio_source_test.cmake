# Plays an authored Audio Source through MCP, as an agent drives one
# (decision 0027): against a headless engine_player on a copy of the
# sample, with the simulation held, the session creates a source that does
# not play on start, one whose sound names nothing catalogued, and an
# entity with no source. audio_source then reads the first as stopped,
# plays it (playing, and still playing once frames have started its
# voice), pauses it (paused across frames), resumes and stops it (stopped
# across frames). The uncatalogued one reads as playing until a frame
# tries to start it, then as stopped, with the log naming why. An unknown
# action and an entity with no source are refused.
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

# The sample's ambient loop, and an identity no asset carries.
set(ambient "bc8dedeb-a71b-4708-8444-e068e79fc81d")
set(nothing "0badc0de-0000-4000-8000-000000000001")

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

function(initialize)
    string(CONCAT requests
        "{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"initialize\",\"params\":"
        "{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
        "\"clientInfo\":{\"name\":\"ctest\",\"version\":\"1\"}}}\n")
    set(requests "${requests}" PARENT_SCOPE)
    set(next_id 1 PARENT_SCOPE)
endfunction()

function(create_all)
    call(entity_create "\"components\":\"{\\\"name\\\":\\\"Hum\\\",\\\"AudioSource\\\":{\\\"sound\\\":\\\"${ambient}\\\",\\\"loop\\\":true,\\\"playOnStart\\\":false}}\"")
    call(entity_create "\"components\":\"{\\\"name\\\":\\\"Mute\\\",\\\"AudioSource\\\":{\\\"sound\\\":\\\"${nothing}\\\",\\\"loop\\\":true,\\\"playOnStart\\\":false}}\"")
    call(entity_create "\"components\":\"{\\\"name\\\":\\\"Bare\\\"}\"")
    set(requests "${requests}" PARENT_SCOPE)
    set(next_id ${next_id} PARENT_SCOPE)
endfunction()

function(run_session name out_var err_var)
    file(WRITE "${SCRATCH}/${name}.jsonl" "${requests}")
    execute_process(
        COMMAND "${PLAYER}" --mcp --headless "${game}"
        WORKING_DIRECTORY "${SCRATCH}"
        INPUT_FILE "${SCRATCH}/${name}.jsonl"
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
        TIMEOUT 240)
    if(NOT code STREQUAL "0")
        message(FATAL_ERROR "the ${name} session failed (exit ${code}):\n${err}")
    endif()
    string(REGEX REPLACE "\r" "" out "${out}")
    set(${out_var} "${out}" PARENT_SCOPE)
    set(${err_var} "${err}" PARENT_SCOPE)
endfunction()

# The structured value a response returned, or the text of its refusal.
function(response out id out_value out_error)
    string(REGEX MATCH "\"id\":${id},[^\n]*" line "${out}")
    if(line STREQUAL "")
        message(FATAL_ERROR "no response ${id}:\n${out}")
    endif()
    string(JSON is_error GET "{${line}" result isError)
    if(is_error)
        string(JSON value GET "{${line}" result content 0 text)
    else()
        string(JSON value GET "{${line}" result structuredContent value)
    endif()
    set(${out_value} "${value}" PARENT_SCOPE)
    set(${out_error} "${is_error}" PARENT_SCOPE)
endfunction()

# The ids the sample gives new entities, read from a first session.
initialize()
create_all()
run_session(create out err)
response("${out}" 1 hum e)
response("${out}" 2 mute e)
response("${out}" 3 bare e)
message(STATUS "Hum is ${hum}, Mute ${mute}, Bare ${bare}")

initialize()
call(pause "")                                            # 1
create_all()                                              # 2 3 4
call(step "\"count\":2")                                  # 5
call(audio_source "\"id\":${hum}")                        # 6
call(audio_source "\"id\":${hum},\"action\":\"play\"")    # 7
call(audio_source "\"id\":${mute},\"action\":\"play\"")   # 8
call(step "\"count\":2")                                  # 9
call(audio_source "\"id\":${hum}")                        # 10
call(audio_source "\"id\":${mute}")                       # 11
call(audio_source "\"id\":${hum},\"action\":\"pause\"")   # 12
call(step "\"count\":2")                                  # 13
call(audio_source "\"id\":${hum}")                        # 14
call(audio_source "\"id\":${hum},\"action\":\"resume\"")  # 15
call(audio_source "\"id\":${hum},\"action\":\"stop\"")    # 16
call(step "\"count\":2")                                  # 17
call(audio_source "\"id\":${hum}")                        # 18
call(audio_source "\"id\":${hum},\"action\":\"shout\"")   # 19
call(audio_source "\"id\":${bare}")                       # 20
run_session(session out err)

set(expected
    6 stopped 7 playing 8 playing 10 playing 11 stopped 12 paused
    14 paused 15 playing 16 stopped 18 stopped)
list(LENGTH expected count)
math(EXPR last "${count} - 1")
foreach(index RANGE 0 ${last} 2)
    math(EXPR next "${index} + 1")
    list(GET expected ${index} id)
    list(GET expected ${next} want)
    response("${out}" ${id} value is_error)
    if(is_error OR NOT value STREQUAL want)
        message(FATAL_ERROR "call ${id} read '${value}', not ${want}:\n${out}")
    endif()
endforeach()
foreach(id 19 20)
    response("${out}" ${id} value is_error)
    if(NOT is_error)
        message(FATAL_ERROR "call ${id} should have been refused: ${value}")
    endif()
endforeach()
if(NOT err MATCHES "stays silent: its sound names no catalogued asset")
    message(FATAL_ERROR "the log does not say why Mute is silent:\n${err}")
endif()
message(STATUS "an agent played, paused, resumed and stopped an Audio Source")

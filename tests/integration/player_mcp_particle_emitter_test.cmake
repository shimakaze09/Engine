# Plays, stops and clears an authored Particle Emitter through MCP, as an
# agent drives one (decision 0027): against a headless engine_player on a
# copy of the sample, with the simulation held, the session creates an
# emitter that does not play on start, its asset a burst of five particles
# that outlive the test, and an entity with no emitter. particle_emitter
# then counts none until it is played, five once a step has run, five
# still after stop and its steps, none after clear, and five again after
# another play and a step. An unknown action and an entity with no emitter
# are refused.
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

# The burst the emitter plays, written into the copy beside its sidecar.
set(burst "5e1f0a2b-3c4d-4e5f-8a6b-7c8d9e0f1a2b")
file(WRITE "${game}/assets/burst.particles"
    "{\"version\": 1, \"rate\": 0, \"looping\": false, \"duration\": 1, "
    "\"bursts\": [{\"time\": 0, \"count\": 5}], \"lifetime\": [100, 100]}")
file(WRITE "${game}/assets/burst.particles.meta"
    "{\"schemaVersion\": 1, \"guid\": \"${burst}\"}\n")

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
    call(entity_create "\"components\":\"{\\\"name\\\":\\\"Sparks\\\",\\\"ParticleEmitter\\\":{\\\"system\\\":\\\"${burst}\\\",\\\"playOnStart\\\":false}}\"")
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
response("${out}" 1 sparks e)
response("${out}" 2 bare e)
message(STATUS "Sparks is ${sparks}, Bare ${bare}")

initialize()
call(pause "")                                                   # 1
create_all()                                                     # 2 3
call(step "\"count\":2")                                         # 4
call(particle_emitter "\"id\":${sparks}")                        # 5
call(particle_emitter "\"id\":${sparks},\"action\":\"play\"")    # 6
call(step "\"count\":2")                                         # 7
call(particle_emitter "\"id\":${sparks}")                        # 8
call(particle_emitter "\"id\":${sparks},\"action\":\"stop\"")    # 9
call(step "\"count\":2")                                         # 10
call(particle_emitter "\"id\":${sparks}")                        # 11
call(particle_emitter "\"id\":${sparks},\"action\":\"clear\"")   # 12
call(particle_emitter "\"id\":${sparks},\"action\":\"play\"")    # 13
call(step "\"count\":2")                                         # 14
call(particle_emitter "\"id\":${sparks}")                        # 15
call(particle_emitter "\"id\":${sparks},\"action\":\"shout\"")   # 16
call(particle_emitter "\"id\":${bare}")                          # 17
run_session(session out err)

set(expected 5 0 6 0 8 5 9 5 11 5 12 0 13 0 15 5)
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
foreach(id 16 17)
    response("${out}" ${id} value is_error)
    if(NOT is_error)
        message(FATAL_ERROR "call ${id} should have been refused: ${value}")
    endif()
endforeach()
message(STATUS "an agent played, stopped and cleared a Particle Emitter")

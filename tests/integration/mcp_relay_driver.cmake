# The relay's side of mcp_relay_test.cmake, run beside a player in one
# execute_process pipeline: waits for the player to name its port in the
# per-user port file somewhere under PROFILE, then runs engine_mcp on
# REQUESTS, writing what it answers to RESPONSES and its exit code to
# RESPONSES.code.
#
# Inputs: RELAY, PROFILE, REQUESTS, RESPONSES, RELAY_ARGS (optional).

foreach(var RELAY PROFILE REQUESTS RESPONSES)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

# The player names its port once it has bootstrapped; 600 looks a tenth
# of a second apart bound the wait without reading a clock.
# The file sits wherever the OS puts per-user data under that profile.
set(found "")
foreach(attempt RANGE 600)
    file(GLOB_RECURSE found "${PROFILE}/*mcp-port")
    if(found)
        break()
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 0.1)
endforeach()
if(NOT found)
    file(WRITE "${RESPONSES}.code" "no port file")
    message(FATAL_ERROR "the player named no port under ${PROFILE}")
endif()

separate_arguments(extra UNIX_COMMAND "${RELAY_ARGS}")
execute_process(
    COMMAND "${RELAY}" ${extra}
    INPUT_FILE "${REQUESTS}"
    OUTPUT_FILE "${RESPONSES}"
    ERROR_VARIABLE relay_err
    RESULT_VARIABLE code
    TIMEOUT 120)
file(WRITE "${RESPONSES}.code" "${code}")
file(WRITE "${RESPONSES}.err" "${relay_err}")

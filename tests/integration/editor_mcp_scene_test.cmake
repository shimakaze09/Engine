# Opens and saves scenes through MCP in the editor, as an agent does beside
# a person (#1622): the relay attaches to engine_editor_app on a scratch
# project of two scenes, whose startup scene the editor opens. The session
# opens the other scene, changes it and runs file.save; is refused a
# scene_open over unsaved changes until it passes discard; and is refused
# a scene_save while playing. Each scene's file must then hold its own
# entities and nothing of the other scene, the dropped changes or the game.
#
# Inputs: RELAY, EDITOR (the executables), SCRATCH (a directory this test
# may replace).

cmake_minimum_required(VERSION 3.28)

foreach(var RELAY EDITOR SCRATCH)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

# A Linux runner with neither an X nor a Wayland display cannot open the
# editor's window; CI runs this under its virtual display.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND
   "$ENV{DISPLAY}" STREQUAL "" AND "$ENV{WAYLAND_DISPLAY}" STREQUAL "")
    message(STATUS "SKIPPED: no X or Wayland display for the editor's window")
    return()
endif()

file(REMOVE_RECURSE "${SCRATCH}")
set(assets "${SCRATCH}/game/assets")
file(WRITE "${SCRATCH}/game/two.project" [=[
{"schemaVersion": 1, "identity": {"name": "two", "organisation": "",
 "version": "0.1.0", "guid": "c5cda74e-ce67-4632-a344-63e526219f0e",
 "engine": "0.1.0"}, "roots": {"content": "assets", "cache": ".cache"},
 "scenes": ["assets/main.scene"], "startupScene": "assets/main.scene"}
]=])
file(WRITE "${assets}/main.scene" [=[
{"version": 6, "entities": [{"persistentId": 1, "components": {
 "Transform": {"position": [0, 0, 0], "rotation": [0, 0, 0, 1],
 "scale": [1, 1, 1], "parentId": 0}, "name": "InMain"}}]}
]=])
file(WRITE "${assets}/other.scene" [=[
{"version": 6, "entities": [{"persistentId": 1, "components": {
 "Transform": {"position": [0, 0, 0], "rotation": [0, 0, 0, 1],
 "scale": [1, 1, 1], "parentId": 0}, "name": "InOther"}}]}
]=])

file(WRITE "${SCRATCH}/session.jsonl" [=[
{"jsonrpc":"2.0","id":0,"method":"initialize","params":{"protocolVersion":"2025-06-18"}}
{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"scene_open","arguments":{"path":"assets/other.scene"}}}
{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"entity_create","arguments":{"components":"{\"name\":\"Added\"}"}}}
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"action","arguments":{"id":"file.save"}}}
{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"entity_create","arguments":{"components":"{\"name\":\"Dropped\"}"}}}
{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"scene_open","arguments":{"path":"assets/main.scene"}}}
{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"scene_open","arguments":{"path":"assets/main.scene","discard":true}}}
{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"action","arguments":{"id":"play.play_stop"}}}
{"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"entity_create","arguments":{"components":"{\"name\":\"Spawned\"}"}}}
{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"scene_save","arguments":{"path":"assets/main.scene"}}}
{"jsonrpc":"2.0","id":10,"method":"tools/call","params":{"name":"action","arguments":{"id":"play.play_stop"}}}
{"jsonrpc":"2.0","id":11,"method":"tools/call","params":{"name":"action","arguments":{"id":"file.save"}}}
]=])

# The editor names its port in the per-user data directory, so it gets a
# profile of its own; the frame cap makes its budget outlast the session.
foreach(var XDG_DATA_HOME HOME APPDATA)
    set(ENV{${var}} "${SCRATCH}/profile")
endforeach()
file(MAKE_DIRECTORY "${SCRATCH}/profile")
set(ENV{ENGINE_CVAR_r_max_fps} 30)
execute_process(
    COMMAND "${CMAKE_COMMAND}" "-DRELAY=${RELAY}"
        "-DPROFILE=${SCRATCH}/profile"
        "-DREQUESTS=${SCRATCH}/session.jsonl"
        "-DRESPONSES=${SCRATCH}/session.out"
        -P "${CMAKE_CURRENT_LIST_DIR}/mcp_relay_driver.cmake"
    COMMAND "${EDITOR}" --mcp-port 0 --max-frames 300 "${SCRATCH}/game"
    WORKING_DIRECTORY "${SCRATCH}"
    OUTPUT_VARIABLE log
    ERROR_VARIABLE log
    RESULTS_VARIABLE codes
    TIMEOUT 300)
list(GET codes 1 editor_code)
file(READ "${SCRATCH}/session.out.code" relay_code)
if(NOT relay_code STREQUAL "0" OR NOT editor_code STREQUAL "0")
    message(FATAL_ERROR "relay exit ${relay_code}, editor exit "
        "${editor_code}:\n${log}")
endif()

file(READ "${SCRATCH}/session.out" responses)

# Fails unless the scene `file` holds exactly the entities named after it.
function(expect_entities file)
    file(READ "${assets}/${file}" text)
    string(REGEX MATCHALL "\"name\": *\"[^\"]*\"" names "${text}")
    list(TRANSFORM names REPLACE "\"name\": *\"([^\"]*)\"" "\\1")
    if(NOT "${names}" STREQUAL "${ARGN}")
        message(FATAL_ERROR "${file} holds '${names}', not '${ARGN}':\n"
            "${responses}")
    endif()
endfunction()
expect_entities(main.scene InMain)
expect_entities(other.scene InOther Added)

foreach(id 1 2 3 4 6 7 8 10 11)
    if(NOT responses MATCHES "\"id\":${id},[^\n]*\"isError\":false")
        message(FATAL_ERROR "call ${id} failed:\n${responses}")
    endif()
endforeach()
# Each refusal names what to run instead.
if(NOT responses MATCHES "\"id\":5,[^\n]*discard[^\n]*\"isError\":true" OR
   NOT responses MATCHES "\"id\":9,[^\n]*play\\.play_stop[^\n]*\"isError\":true")
    message(FATAL_ERROR "scene_open over unsaved changes and scene_save in "
        "Play must be refused:\n${responses}")
endif()
message(STATUS "each scene's file holds its own entities")

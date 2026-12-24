# Captures frames through MCP from a windowed engine_player, as an agent
# looks at what its change drew (decision 0027): the session asks capture
# for a PNG at once, while the window is still black for a scene that is not
# ready to show, then steps the sample and asks for another, and
# capture_report must say that one was written. Both files must be the
# window's size and hold a rendered picture, not a window of one colour.
# Standard output must still carry nothing but one response line per
# request.
#
# Inputs: PLAYER (the executable), SAMPLE (the sample project directory),
# SCRATCH (a directory this test may replace).

cmake_minimum_required(VERSION 3.28)

foreach(var PLAYER SAMPLE SCRATCH)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

file(REMOVE_RECURSE "${SCRATCH}")
file(MAKE_DIRECTORY "${SCRATCH}")

file(WRITE "${SCRATCH}/requests.jsonl"
    "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":"
    "{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},"
    "\"clientInfo\":{\"name\":\"ctest\",\"version\":\"1\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":"
    "{\"name\":\"capture\",\"arguments\":{\"path\":\"first.png\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":"
    "{\"name\":\"step\",\"arguments\":{\"count\":10}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":"
    "{\"name\":\"capture\",\"arguments\":{\"path\":\"frame.png\"}}}\n"
    "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\",\"params\":"
    "{\"name\":\"capture_report\"}}\n")

execute_process(
    COMMAND "${PLAYER}" --mcp "${SAMPLE}"
    WORKING_DIRECTORY "${SCRATCH}"
    INPUT_FILE "${SCRATCH}/requests.jsonl"
    RESULT_VARIABLE code
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err
    TIMEOUT 240)
if(NOT code STREQUAL "0")
    message(FATAL_ERROR "exit ${code}:\n${out}\n${err}")
endif()
if(err MATCHES "render device: null backend")
    message(STATUS "SKIPPED: no rendering device")
    return()
endif()

string(REGEX REPLACE "\r" "" out "${out}")
string(REGEX REPLACE "\n$" "" out "${out}")
string(REPLACE ";" "\;" out "${out}")
string(REPLACE "\n" ";" lines "${out}")
list(LENGTH lines count)
if(NOT count EQUAL 5)
    message(FATAL_ERROR "${count} stdout lines, expected 5:\n${out}")
endif()
list(GET lines 3 capture)
string(JSON capture_error GET "${capture}" result isError)
list(GET lines 4 report)
string(JSON written GET "${report}" result structuredContent value)
string(JSON report_text GET "${report}" result content 0 text)
if(capture_error OR NOT written)
    message(FATAL_ERROR "the capture was not written: ${capture}\n${report}")
endif()

foreach(name first.png frame.png)
    set(png "${SCRATCH}/${name}")
    if(NOT EXISTS "${png}")
        message(FATAL_ERROR "capture_report said '${report_text}', but there "
            "is no ${png}")
    endif()
    # The IHDR chunk follows the 8-byte signature: length, "IHDR", then the
    # width and height as 4-byte big-endian integers at bytes 16 and 20.
    file(READ "${png}" header LIMIT 24 HEX)
    string(SUBSTRING "${header}" 32 8 width_hex)
    string(SUBSTRING "${header}" 40 8 height_hex)
    math(EXPR width "0x${width_hex}")
    math(EXPR height "0x${height_hex}")
    file(SIZE "${png}" bytes)
    # A PNG of one colour, as the engine writes it, takes 0.03 bytes a pixel;
    # the sample's scene, whose view holds only the sky, takes 0.10.
    math(EXPR fewest "${width} * ${height} / 20")
    if(width LESS 64 OR height LESS 64 OR bytes LESS fewest)
        message(FATAL_ERROR "${png} is ${width}x${height} in ${bytes} bytes, "
            "not a rendered frame")
    endif()
    message(STATUS "${name}: ${width}x${height}, ${bytes} bytes")
endforeach()

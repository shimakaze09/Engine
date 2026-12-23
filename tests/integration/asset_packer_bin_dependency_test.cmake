# Verifies external glTF .bin edits force a recook (PR #51 review):
# dependency correctness is a cooker invariant, found from the glTF itself
# with no flag asking for it. A .bin that is not there fails the cook by
# name, percent-decoded as the file on disk is, and keeps the last output.

if(NOT DEFINED ASSET_PACKER OR NOT DEFINED SRC_GLTF OR NOT DEFINED SRC_BIN
   OR NOT DEFINED WORKDIR)
    message(FATAL_ERROR "ASSET_PACKER, SRC_GLTF, SRC_BIN, WORKDIR required")
endif()

file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${WORKDIR}")
get_filename_component(gltf_name "${SRC_GLTF}" NAME)
get_filename_component(bin_name "${SRC_BIN}" NAME)
file(COPY "${SRC_GLTF}" "${SRC_BIN}" DESTINATION "${WORKDIR}")
set(input "${WORKDIR}/${gltf_name}")
set(bin "${WORKDIR}/${bin_name}")
set(output "${WORKDIR}/bin_dep.mesh")

execute_process(
    COMMAND "${ASSET_PACKER}" "${input}" "${output}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE first_output
    ERROR_VARIABLE first_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "initial cook failed: ${first_error}")
endif()
if(NOT EXISTS "${output}")
    message(FATAL_ERROR "initial cook produced no output")
endif()

execute_process(
    COMMAND "${ASSET_PACKER}" "${input}" "${output}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE second_output
    ERROR_VARIABLE second_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "unchanged recook failed: ${second_error}")
endif()
if(NOT second_output MATCHES "asset up-to-date; skipped recook")
    message(FATAL_ERROR
        "unchanged source was not skipped: ${second_output}")
endif()

# Change the external buffer's content hash while leaving the .gltf
# untouched; cgltf reads only the declared byteLength, so a trailing
# byte keeps the source cookable.
file(APPEND "${bin}" "x")

execute_process(
    COMMAND "${ASSET_PACKER}" "${input}" "${output}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE third_output
    ERROR_VARIABLE third_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "post-edit recook failed: ${third_error}")
endif()
if(third_output MATCHES "asset up-to-date; skipped recook")
    message(FATAL_ERROR
        "edited .bin did not force a recook: ${third_output}")
endif()

file(SHA256 "${output}" cooked)
file(READ "${input}" document)
string(REPLACE "${bin_name}" "not%20copied.bin" document "${document}")
file(WRITE "${input}" "${document}")
execute_process(
    COMMAND "${ASSET_PACKER}" "${input}" "${output}"
    RESULT_VARIABLE result
    OUTPUT_QUIET
    ERROR_VARIABLE missing_error
)
if(result EQUAL 0)
    message(FATAL_ERROR "a model without its buffer cooked")
endif()
if(NOT missing_error MATCHES "cannot load not copied\\.bin \\(file not found\\)")
    message(FATAL_ERROR "the missing buffer is not named: ${missing_error}")
endif()
file(SHA256 "${output}" kept)
if(NOT kept STREQUAL cooked)
    message(FATAL_ERROR "the failed cook changed the previous output")
endif()

file(REMOVE_RECURSE "${WORKDIR}")

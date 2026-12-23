# Verifies a recook triggered by an import-settings change (a scaleFactor
# edit in the SOURCE's authored ".meta" sidecar) also regenerates the
# thumbnail (audit M-28): the thumbnail skip-gate used to hash only the
# source bytes, so a settings-driven recook re-listed a stale PNG in the
# cook manifest. The settings are read from the source's sidecar, never
# from the cooked record, which is derived and regenerable. A thumbnail that
# was deleted without its checksum, a mesh's or a texture's, is made again too.

if(NOT DEFINED ASSET_PACKER OR NOT DEFINED SRC_GLTF OR NOT DEFINED SRC_BIN
   OR NOT DEFINED WORKDIR)
    message(FATAL_ERROR "ASSET_PACKER, SRC_GLTF, SRC_BIN, WORKDIR required")
endif()

file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${WORKDIR}")
get_filename_component(gltf_name "${SRC_GLTF}" NAME)
file(COPY "${SRC_GLTF}" "${SRC_BIN}" DESTINATION "${WORKDIR}")
set(output "${WORKDIR}/thumb_settings.mesh")

execute_process(
    COMMAND "${ASSET_PACKER}" "${WORKDIR}/${gltf_name}" "${output}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE cook_output
    ERROR_VARIABLE cook_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "initial cook failed: ${cook_error}")
endif()
if(NOT cook_output MATCHES "generated thumbnail")
    message(FATAL_ERROR "initial cook did not generate a thumbnail")
endif()

file(WRITE "${WORKDIR}/${gltf_name}.meta"
    "{\"schemaVersion\":1,"
    "\"guid\":\"2f1c8a30-5b64-4d92-9c07-8e3a61f5d4b2\","
    "\"importSettings\":{\"scaleFactor\":2.0}}")

execute_process(
    COMMAND "${ASSET_PACKER}" "${WORKDIR}/${gltf_name}" "${output}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE recook_output
    ERROR_VARIABLE recook_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "settings-change recook failed: ${recook_error}")
endif()
if(recook_output MATCHES "asset up-to-date")
    message(FATAL_ERROR "settings change did not trigger a recook")
endif()
if(recook_output MATCHES "thumbnail up-to-date")
    message(FATAL_ERROR
        "settings-change recook skipped the thumbnail; the skip-gate hash "
        "must include the import-settings hash")
endif()
if(NOT recook_output MATCHES "generated thumbnail")
    message(FATAL_ERROR "settings-change recook did not regenerate the "
        "thumbnail")
endif()

# Cooks `source` to `made` until its thumbnail `picture` is there, deletes that
# and requires that the next cook makes it again.
function(delete_thumbnail source made picture)
    foreach(deleted no yes)
        execute_process(
            COMMAND "${ASSET_PACKER}" "${source}" "${made}"
            RESULT_VARIABLE code
            OUTPUT_VARIABLE out
            ERROR_VARIABLE err
        )
        if(NOT code EQUAL 0 OR NOT EXISTS "${picture}")
            message(FATAL_ERROR "no thumbnail (deleted before: ${deleted}, "
                "exit ${code}): ${out}${err}")
        endif()
        if(NOT deleted)
            file(REMOVE "${picture}")
        endif()
    endforeach()
endfunction()

set(texture "${WORKDIR}/gold.png")
configure_file("${WORKDIR}/.thumbnails/thumb_settings.mesh.png" "${texture}"
    COPYONLY)
delete_thumbnail("${WORKDIR}/${gltf_name}" "${output}"
    "${WORKDIR}/.thumbnails/thumb_settings.mesh.png")
delete_thumbnail("${texture}" "${texture}"
    "${WORKDIR}/.thumbnails/gold.png.png")

file(REMOVE_RECURSE "${WORKDIR}")

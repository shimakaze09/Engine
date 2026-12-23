# Verifies the runtime mesh loader surfaces cooked-asset staleness
# (issue #81) and rejects torn generations (audit #211): a cooked mesh
# whose source changed after the last cook logs a once-per-asset warning
# through the production load path, so does one whose external buffer
# changed (#681), naming it, a stamped-but-missing sidecar rejects
# the load, and a fresh cook or never-certified mesh stays silent. A
# cooked set moved with its source keeps the check, whatever directory
# the cook and the load each ran in, and so does one renamed with it
# outside the engine, whatever model has the old name (#1637).

if(NOT DEFINED ASSET_PACKER OR NOT DEFINED STALE_HOST OR NOT DEFINED SRC_GLTF
   OR NOT DEFINED SRC_BIN OR NOT DEFINED WORKDIR)
    message(FATAL_ERROR
        "ASSET_PACKER, STALE_HOST, SRC_GLTF, SRC_BIN, WORKDIR required")
endif()

file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${WORKDIR}")
get_filename_component(gltf_name "${SRC_GLTF}" NAME)
file(COPY "${SRC_GLTF}" "${SRC_BIN}" DESTINATION "${WORKDIR}")
set(source "${WORKDIR}/${gltf_name}")
set(output "${WORKDIR}/stale_runtime.mesh")

execute_process(
    COMMAND "${ASSET_PACKER}" "${source}" "${output}"
    RESULT_VARIABLE result
    ERROR_VARIABLE cook_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "cook failed: ${cook_error}")
endif()

# Boundary: a fresh cook must load without any staleness warning.
execute_process(
    COMMAND "${STALE_HOST}" "${output}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE fresh_output
    ERROR_VARIABLE fresh_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fresh-cook load failed: ${fresh_error}")
endif()
if(fresh_output MATCHES "stale cooked asset")
    message(FATAL_ERROR "fresh cook falsely reported stale: ${fresh_output}")
endif()

# Change the source after the cook; the runtime must surface staleness.
file(APPEND "${source}" "\n")
execute_process(
    COMMAND "${STALE_HOST}" "${output}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stale_output
    ERROR_VARIABLE stale_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "stale-source load failed: ${stale_error}")
endif()
if(NOT stale_output MATCHES "stale cooked asset")
    message(FATAL_ERROR
        "runtime loaded a stale cooked mesh silently: ${stale_output}")
endif()

# Boundary: the warning is once per asset even across repeated loads.
string(REGEX MATCHALL "stale cooked asset" stale_matches "${stale_output}")
list(LENGTH stale_matches stale_count)
if(NOT stale_count EQUAL 1)
    message(FATAL_ERROR
        "expected exactly one staleness warning, got ${stale_count}")
endif()

# A dependency the cook read beside the source (#681): recook so the
# source is current, then edit the external buffer. The runtime must say
# the asset is stale and name the buffer, not stay silent because the
# glTF itself is unchanged.
execute_process(
    COMMAND "${ASSET_PACKER}" "${source}" "${output}"
    RESULT_VARIABLE result
    ERROR_VARIABLE recook_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "recook failed: ${recook_error}")
endif()
execute_process(
    COMMAND "${STALE_HOST}" "${output}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE recooked_output
    ERROR_VARIABLE recooked_error
)
if(NOT result EQUAL 0 OR recooked_output MATCHES "stale cooked asset")
    message(FATAL_ERROR
        "recooked mesh did not load cleanly: ${recooked_output}${recooked_error}")
endif()
get_filename_component(bin_name "${SRC_BIN}" NAME)
file(APPEND "${WORKDIR}/${bin_name}" "edited")
execute_process(
    COMMAND "${STALE_HOST}" "${output}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE dependency_output
    ERROR_VARIABLE dependency_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "stale-dependency load failed: ${dependency_error}")
endif()
if(NOT dependency_output MATCHES "stale cooked asset \\(dependency [^\n]*${bin_name}")
    message(FATAL_ERROR
        "runtime loaded a mesh whose buffer changed silently: ${dependency_output}")
endif()
string(REGEX MATCHALL "stale cooked asset" dependency_matches
       "${dependency_output}")
list(LENGTH dependency_matches dependency_count)
if(NOT dependency_count EQUAL 1)
    message(FATAL_ERROR
        "expected exactly one dependency warning, got ${dependency_count}")
endif()

# Boundary (#211): removing a stamped sidecar while the cook stamp still
# certifies it is a torn generation, and the load must now be rejected.
file(REMOVE "${output}.cookmeta")
execute_process(
    COMMAND "${STALE_HOST}" "${output}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE torn_output
    ERROR_VARIABLE torn_error
)
if(result EQUAL 0)
    message(FATAL_ERROR
        "runtime accepted a torn cook generation (stamped sidecar missing)")
endif()

# Boundary: a mesh without any sidecars or cook stamp (never-certified
# content) loads silently.
file(REMOVE "${output}.cookstamp")
execute_process(
    COMMAND "${STALE_HOST}" "${output}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE bare_output
    ERROR_VARIABLE bare_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "sidecar-less load failed: ${bare_error}")
endif()
if(bare_output MATCHES "stale cooked asset")
    message(FATAL_ERROR
        "sidecar-less mesh falsely reported stale: ${bare_output}")
endif()

# The record names the source relative to itself, so the check finds it
# whatever directory the cook ran in and wherever the set later moves:
# cook from inside the work directory with relative paths, move the whole
# folder, and load it from a third working directory.
file(MAKE_DIRECTORY "${WORKDIR}/kit")
file(COPY "${SRC_GLTF}" "${SRC_BIN}" DESTINATION "${WORKDIR}/kit")
execute_process(
    COMMAND "${ASSET_PACKER}" "kit/${gltf_name}" "kit/relative.mesh"
    WORKING_DIRECTORY "${WORKDIR}"
    RESULT_VARIABLE result
    ERROR_VARIABLE relative_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "relative cook failed: ${relative_error}")
endif()
file(RENAME "${WORKDIR}/kit" "${WORKDIR}/moved")
file(APPEND "${WORKDIR}/moved/${gltf_name}" "\n")
file(MAKE_DIRECTORY "${WORKDIR}/elsewhere")
execute_process(
    COMMAND "${STALE_HOST}" "${WORKDIR}/moved/relative.mesh"
    WORKING_DIRECTORY "${WORKDIR}/elsewhere"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE moved_output
    ERROR_VARIABLE moved_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "moved-set load failed: ${moved_error}")
endif()
if(NOT moved_output MATCHES "stale cooked asset \\(source changed")
    message(FATAL_ERROR
        "a moved cooked set lost its staleness check: ${moved_output}")
endif()

# Renamed by hand with all it was cooked to, a model leaves a record that
# names both as they were, and its old name to whatever comes next. The load
# looks at the model's own file: nothing is stale until that one changes.
set(kit "${WORKDIR}/renamed")
file(MAKE_DIRECTORY "${kit}")
file(COPY "${SRC_BIN}" DESTINATION "${kit}")
configure_file("${SRC_GLTF}" "${kit}/hero.gltf" COPYONLY)
execute_process(
    COMMAND "${ASSET_PACKER}" "${kit}/hero.gltf" "${kit}/hero.mesh"
    RESULT_VARIABLE result
    ERROR_VARIABLE renamed_error
)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "cooking the model to rename failed: ${renamed_error}")
endif()
file(GLOB set_files RELATIVE "${kit}" "${kit}/hero.*")
foreach(file IN LISTS set_files)
    string(REGEX REPLACE "^hero\\." "tank." renamed "${file}")
    file(RENAME "${kit}/${file}" "${kit}/${renamed}")
endforeach()
file(WRITE "${kit}/hero.gltf" "another model")
foreach(own_file IN ITEMS unchanged changed)
    if(own_file STREQUAL "changed")
        file(APPEND "${kit}/tank.gltf" "\n")
    endif()
    execute_process(
        COMMAND "${STALE_HOST}" "${kit}/tank.mesh"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE renamed_output
        ERROR_VARIABLE renamed_error
    )
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "renamed-set load failed: ${renamed_error}")
    endif()
    set(stale FALSE)
    if(renamed_output MATCHES "stale cooked asset \\(source changed")
        set(stale TRUE)
    endif()
    if((stale AND own_file STREQUAL "unchanged") OR
       (NOT stale AND own_file STREQUAL "changed"))
        message(FATAL_ERROR "a renamed set whose model is ${own_file} "
            "(stale: ${stale}): ${renamed_output}")
    endif()
endforeach()

file(REMOVE_RECURSE "${WORKDIR}")

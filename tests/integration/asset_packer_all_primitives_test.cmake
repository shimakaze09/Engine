# Verifies importSettings.importAllPrimitives (#1109) through the real
# packer on a file of 2 meshes x 2 primitives:
# - on, which a sidecar that does not set it is, the selected primitive
#   cooks to <stem>.mesh as before and the
#   other three to <stem>.<mesh>_<primitive>.mesh, each with its
#   .cookmeta recording its own indices, each named in the cook stamp
#   with a sub-asset local id, and nothing is reported as not imported;
# - a cook from scratch gives every sub-asset the same local id;
# - with another primitive selected, that one is <stem>.mesh and the
#   first is a sub-asset instead;
# - switched off, the sub-assets are retired and the three left out are
#   named again;
# - --init-meta, giving the source a sidecar again from its cook record,
#   carries "off" over rather than taking today's default, and "on" over
#   as the default it is.

if(NOT DEFINED ASSET_PACKER OR NOT DEFINED MULTI_GLTF OR NOT DEFINED WORKDIR)
    message(FATAL_ERROR "ASSET_PACKER, MULTI_GLTF, WORKDIR required")
endif()

file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${WORKDIR}")
file(COPY "${MULTI_GLTF}" DESTINATION "${WORKDIR}")
get_filename_component(name "${MULTI_GLTF}" NAME)
get_filename_component(stem "${MULTI_GLTF}" NAME_WE)
set(source "${WORKDIR}/${name}")
set(primary "${WORKDIR}/${stem}.mesh")
set(guid "6b0f2a57-8d1e-4c3a-9f6e-2d7b5c1e8a40")

# Writes the source's sidecar; with no settings, it has no importSettings.
function(write_meta settings)
    if(settings STREQUAL "")
        file(WRITE "${source}.meta"
             "{\"schemaVersion\":1,\"guid\":\"${guid}\"}\n")
        return()
    endif()
    file(WRITE "${source}.meta"
         "{\"schemaVersion\":1,\"guid\":\"${guid}\","
         "\"importSettings\":{${settings}}}\n")
endfunction()

# Cooks the source to <stem>.mesh; sets cook_error (stderr).
function(cook)
    execute_process(
        COMMAND "${ASSET_PACKER}" "${source}" "${primary}"
        WORKING_DIRECTORY "${WORKDIR}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE cook_output
        ERROR_VARIABLE cook_error)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "cook failed (${result}):\n${cook_output}${cook_error}")
    endif()
    set(cook_error "${cook_error}" PARENT_SCOPE)
endfunction()

function(expect_file path what)
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "${what}: ${path} is missing")
    endif()
endfunction()

function(expect_no_file path what)
    if(EXISTS "${path}")
        message(FATAL_ERROR "${what}: ${path} is still there")
    endif()
endfunction()

function(expect text needle what)
    string(FIND "${text}" "${needle}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "${what}: no '${needle}' in:\n${text}")
    endif()
endfunction()

function(expect_not text needle what)
    string(FIND "${text}" "${needle}" at)
    if(NOT at EQUAL -1)
        message(FATAL_ERROR "${what}: unexpected '${needle}' in:\n${text}")
    endif()
endfunction()

# The cookmeta of `mesh` records mesh `m` primitive `p`.
function(expect_indices mesh m p what)
    file(READ "${mesh}.cookmeta" cookmeta)
    string(REGEX MATCH "\"meshIndex\":[ ]*${m}[,}\n ]" meshHit "${cookmeta}")
    string(REGEX MATCH "\"primitiveIndex\":[ ]*${p}[,}\n ]" primHit
           "${cookmeta}")
    if(meshHit STREQUAL "" OR primHit STREQUAL "")
        message(FATAL_ERROR "${what}: ${mesh}.cookmeta does not record mesh "
            "${m} primitive ${p}:\n${cookmeta}")
    endif()
endfunction()

# The stamp's ASSET lines, which carry each output's local id.
function(asset_lines out)
    file(STRINGS "${primary}.cookstamp" lines REGEX "^ASSET ")
    set(${out} "${lines}" PARENT_SCOPE)
endfunction()

# On by default, with the default selection.
write_meta("")
cook()
expect_file("${primary}" "the selected primitive")
expect_indices("${primary}" 0 0 "the selected primitive")
expect_file("${WORKDIR}/${stem}.Body_1.mesh" "mesh 0 primitive 1")
expect_indices("${WORKDIR}/${stem}.Body_1.mesh" 0 1 "mesh 0 primitive 1")
expect_file("${WORKDIR}/${stem}.Props_0.mesh" "mesh 1 primitive 0")
expect_indices("${WORKDIR}/${stem}.Props_0.mesh" 1 0 "mesh 1 primitive 0")
expect_file("${WORKDIR}/${stem}.Props_1.mesh" "mesh 1 primitive 1")
expect_indices("${WORKDIR}/${stem}.Props_1.mesh" 1 1 "mesh 1 primitive 1")
expect_not("${cook_error}" "not imported" "every primitive imported")
asset_lines(first)
foreach(sub "${stem}.mesh" "${stem}.Body_1.mesh" "${stem}.Props_0.mesh"
        "${stem}.Props_1.mesh")
    string(REGEX MATCH "ASSET [0-9a-f]+ ${sub}" hit "${first}")
    if(hit STREQUAL "")
        message(FATAL_ERROR "the stamp names no local id for ${sub}:\n${first}")
    endif()
endforeach()

# From scratch, every local id is the same.
file(GLOB outputs "${WORKDIR}/${stem}.*mesh*")
file(REMOVE ${outputs})
file(REMOVE_RECURSE "${WORKDIR}/.thumbnails")
cook()
asset_lines(again)
if(NOT first STREQUAL again)
    message(FATAL_ERROR "the local ids changed across a cook from scratch:\n"
        "${first}\nthen\n${again}")
endif()

# Another selection: mesh 1 primitive 1 is the primary, mesh 0 primitive
# 0 a sub-asset.
write_meta("\"meshIndex\":1,\"primitiveIndex\":1,\"importAllPrimitives\":true")
cook()
expect_indices("${primary}" 1 1 "the selected primitive")
expect_file("${WORKDIR}/${stem}.Body_0.mesh" "the first, now a sub-asset")
expect_indices("${WORKDIR}/${stem}.Body_0.mesh" 0 0 "the first")
expect_no_file("${WORKDIR}/${stem}.Props_1.mesh" "the selected primitive")

# Off: the sub-assets are retired and the rest named as left out.
write_meta("\"meshIndex\":0,\"primitiveIndex\":0,\"importAllPrimitives\":false")
cook()
foreach(sub Body_0 Body_1 Props_0 Props_1)
    expect_no_file("${WORKDIR}/${stem}.${sub}.mesh" "off")
    expect_no_file("${WORKDIR}/${stem}.${sub}.mesh.cookmeta" "off")
endforeach()
expect("${cook_error}" "the other 3 are not imported" "off")
expect("${cook_error}" "importSettings.importAllPrimitives" "off: the hint")

# Recovers the source's settings from its cook record into a new sidecar,
# whose text it sets in `out`.
function(recover_meta out)
    file(REMOVE "${source}.meta")
    execute_process(COMMAND "${ASSET_PACKER}" --init-meta "${WORKDIR}"
        RESULT_VARIABLE result OUTPUT_VARIABLE init_output
        ERROR_VARIABLE init_error)
    if(NOT result EQUAL 0 OR NOT EXISTS "${source}.meta")
        message(FATAL_ERROR "--init-meta failed (${result}):\n"
            "${init_output}${init_error}")
    endif()
    file(READ "${source}.meta" text)
    set(${out} "${text}" PARENT_SCOPE)
endfunction()

recover_meta(recovered)
expect("${recovered}" "\"importAllPrimitives\": false"
       "init-meta: an off cook stays off")

write_meta("")
cook()
recover_meta(recovered)
expect("${recovered}" "\"meshIndex\": 0" "init-meta: the settings recovered")
expect_not("${recovered}" "importAllPrimitives"
           "init-meta: an on cook takes the default")

message(STATUS "every primitive cooks as a sub-asset, and off retires them")

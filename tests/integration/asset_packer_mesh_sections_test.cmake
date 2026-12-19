# Verifies importSettings.primitivesAsSections through the real packer on
# a file of 2 meshes x 2 primitives, each primitive its own material:
# - on, with importAllPrimitives off, the selected mesh's two primitives cook into <stem>.mesh, a v4
#   mesh of two sections with slots 0 and 1, its .cookmeta recording the
#   format, the layout and both primitives as cooked there, its two glTF
#   materials into <stem>.<material>.mat, named in the cook stamp, and the
#   other mesh named on stderr as not imported;
# - with importAllPrimitives too, the other mesh and its materials cook
#   the same way, <stem>.<mesh>.mesh named in the cook stamp with a local
#   id, and nothing is reported as not imported;
# - a cook from scratch writes every mesh, material and the prefab byte
#   for byte the same;
# - with the other mesh selected, it is <stem>.mesh and the first is the
#   sub-asset;
# - switched off, the meshes of sections and the materials are retired and
#   one primitive per .mesh cooks again.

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

function(write_meta settings)
    file(WRITE "${source}.meta"
         "{\"schemaVersion\":1,\"guid\":\"${guid}\","
         "\"importSettings\":{${settings}}}\n")
endfunction()

# Cooks the source to <stem>.mesh; sets cook_output and cook_error.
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
    set(cook_output "${cook_output}" PARENT_SCOPE)
    set(cook_error "${cook_error}" PARENT_SCOPE)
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

# The mesh at `path` is v4 with 6 vertices and 6 indices, no optional
# streams and two sections: indices 0-2 with slot 0, 3-5 with slot 1.
# Read as little-endian words after the magic: version, vertex count,
# index count, streams, section count, then each section's first index,
# index count and slot.
function(expect_two_sections path what)
    file(READ "${path}" words OFFSET 4 LIMIT 44 HEX)
    set(want "04000000" "06000000" "06000000" "00000000" "02000000"
             "00000000" "03000000" "00000000"
             "03000000" "03000000" "01000000")
    string(REPLACE ";" "" want "${want}")
    if(NOT words STREQUAL want)
        message(FATAL_ERROR "${what}: ${path} begins ${words}, not ${want}")
    endif()
endfunction()

# The cookmeta of `mesh` as JSON.
function(cookmeta mesh out)
    file(READ "${mesh}.cookmeta" text)
    set(${out} "${text}" PARENT_SCOPE)
endfunction()

function(expect_json json value what)
    string(JSON got GET "${json}" ${ARGN})
    if(NOT got STREQUAL value)
        message(FATAL_ERROR "${what}: ${ARGN} is '${got}', not '${value}':\n"
            "${json}")
    endif()
endfunction()

# On, alone: mesh 0's two primitives are the two sections of <stem>.mesh.
write_meta("\"primitivesAsSections\":true,\"importAllPrimitives\":false")
cook()
expect_two_sections("${primary}" "the selected mesh")
expect("${cook_output}" "sections=2" "the cook's summary")
cookmeta("${primary}" meta)
expect_json("${meta}" 4 "the format" assetFormatVersion)
expect_json("${meta}" "position_normal" "the layout" importSettings
            interleavedLayout)
expect_json("${meta}" ON "the setting" importSettings primitivesAsSections)
expect_json("${meta}" 0 "the mesh" importSettings meshIndex)
expect_json("${meta}" "${stem}.mesh" "the first primitive" sourceContents 0
            output)
expect_json("${meta}" "${stem}.mesh" "the second primitive" sourceContents 1
            output)
expect("${cook_error}"
       "holds 2 meshes; a .mesh of sections holds one, so mesh 0 is cooked "
       "and the other 1 are not imported" "what was cooked")
expect("${cook_error}" "not imported: mesh 1 'Props' (2 primitives)"
       "the mesh left out")
expect_not("${cook_error}" "(material 'Hair')"
           "the selected mesh's second primitive")
expect_file("${WORKDIR}/${stem}.Skin.mat" "the first section's material")
expect_file("${WORKDIR}/${stem}.Hair.mat" "the second section's material")
expect_no_file("${WORKDIR}/${stem}.Wood.mat" "a material of the mesh left out")
file(STRINGS "${primary}.cookstamp" assets REGEX "^ASSET ")
foreach(sub "${stem}.Skin.mat" "${stem}.Hair.mat")
    string(REGEX MATCH "ASSET [0-9a-f]+ ${sub}" hit "${assets}")
    if(hit STREQUAL "")
        message(FATAL_ERROR "the stamp names no local id for ${sub}:\n${assets}")
    endif()
endforeach()

# With importAllPrimitives, the other mesh is a mesh of sections too.
write_meta("\"primitivesAsSections\":true,\"importAllPrimitives\":true")
cook()
expect_two_sections("${primary}" "the selected mesh")
expect_two_sections("${WORKDIR}/${stem}.Props.mesh" "the other mesh")
cookmeta("${WORKDIR}/${stem}.Props.mesh" props)
expect_json("${props}" 1 "the other mesh's index" importSettings meshIndex)
expect_not("${cook_error}" "not imported" "every mesh imported")
cookmeta("${primary}" meta)
expect_json("${meta}" "${stem}.Props.mesh" "mesh 1 primitive 1"
            sourceContents 3 output)
expect_json("${meta}" "${stem}.prefab" "the model prefab" modelPrefab)
file(STRINGS "${primary}.cookstamp" assets REGEX "^ASSET ")
foreach(sub "${stem}.mesh" "${stem}.Props.mesh" "${stem}.prefab"
        "${stem}.Wood.mat" "${stem}.Metal.mat")
    string(REGEX MATCH "ASSET [0-9a-f]+ ${sub}" hit "${assets}")
    if(hit STREQUAL "")
        message(FATAL_ERROR "the stamp names no local id for ${sub}:\n${assets}")
    endif()
endforeach()
foreach(sub Body_1 Props_0 Props_1)
    expect_no_file("${WORKDIR}/${stem}.${sub}.mesh" "no per-primitive mesh")
endforeach()

# From scratch, a cook writes the same bytes: every mesh, material and
# the prefab, as #988's closure asks of the cooked output.
set(outputs "${stem}.mesh" "${stem}.Props.mesh" "${stem}.Skin.mat"
    "${stem}.Hair.mat" "${stem}.Wood.mat" "${stem}.Metal.mat"
    "${stem}.prefab")
foreach(output IN LISTS outputs)
    file(READ "${WORKDIR}/${output}" "first_${output}" HEX)
    file(REMOVE "${WORKDIR}/${output}" "${WORKDIR}/${output}.cookmeta")
endforeach()
file(REMOVE "${primary}.cookstamp")
file(REMOVE_RECURSE "${WORKDIR}/.thumbnails")
cook()
foreach(output IN LISTS outputs)
    file(READ "${WORKDIR}/${output}" again HEX)
    if(NOT again STREQUAL "${first_${output}}")
        message(FATAL_ERROR "a cook from scratch wrote ${output} differently")
    endif()
endforeach()

# The other mesh selected: it is the primary, the first the sub-asset.
write_meta("\"meshIndex\":1,\"primitivesAsSections\":true,\"importAllPrimitives\":true")
cook()
expect_two_sections("${primary}" "the selected mesh")
cookmeta("${primary}" meta)
expect_json("${meta}" 1 "the selected mesh's index" importSettings meshIndex)
expect_two_sections("${WORKDIR}/${stem}.Body.mesh" "the first mesh")
expect_no_file("${WORKDIR}/${stem}.Props.mesh" "the selected mesh")

# Off: the meshes of sections are retired and primitives cook one each.
write_meta("\"importAllPrimitives\":true")
cook()
expect_no_file("${WORKDIR}/${stem}.Body.mesh" "off")
expect_no_file("${WORKDIR}/${stem}.Body.mesh.cookmeta" "off")
foreach(material Skin Hair Wood Metal)
    expect_no_file("${WORKDIR}/${stem}.${material}.mat" "off: the materials")
endforeach()
expect_file("${WORKDIR}/${stem}.Body_1.mesh" "off: one primitive per mesh")
file(READ "${primary}" words OFFSET 4 LIMIT 4 HEX)
if(NOT words STREQUAL "01000000")
    message(FATAL_ERROR "off: the primary is version ${words}, not 1")
endif()

message(STATUS "a mesh's primitives cook as its sections with their "
    "materials, and off retires them")

# Verifies that a cook records what became of every primitive of a
# multi-primitive source in its primary .cookmeta (#1109,
# engine/content/source_contents.h), through the real packer on a file of
# 2 meshes x 2 primitives (Body: Skin, Hair; Props: Wood, Metal):
# - with Import All Primitives on, all four list their cooked file, the
#   selected one the primary, and the model prefab is named;
# - off, the selected primitive lists the primary and the other three
#   say they were not selected, and no prefab is named;
# - selecting mesh 1 primitive 1 moves the primary to that entry;
# - a single-primitive source records nothing, so its .cookmeta is as it
#   was before the record existed.

foreach(var ASSET_PACKER MULTI_GLTF SINGLE_GLTF WORKDIR)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${WORKDIR}")
file(COPY "${MULTI_GLTF}" "${SINGLE_GLTF}" DESTINATION "${WORKDIR}")
get_filename_component(multi_name "${MULTI_GLTF}" NAME)
get_filename_component(stem "${MULTI_GLTF}" NAME_WE)
get_filename_component(single_name "${SINGLE_GLTF}" NAME)
get_filename_component(single_stem "${SINGLE_GLTF}" NAME_WE)
set(guid "3c9d4e71-0a2b-4f5c-8d6e-7f8091a2b3c4")

# Cooks `name` to <stem>.mesh under `settings` and reads its .cookmeta
# into `out`.
function(cook name out_stem settings out)
    file(WRITE "${WORKDIR}/${name}.meta"
         "{\"schemaVersion\":1,\"guid\":\"${guid}\","
         "\"importSettings\":{${settings}}}\n")
    execute_process(
        COMMAND "${ASSET_PACKER}" "${name}" "${out_stem}.mesh"
        WORKING_DIRECTORY "${WORKDIR}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE cook_output
        ERROR_VARIABLE cook_error)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "cook failed (${result}):\n${cook_output}${cook_error}")
    endif()
    file(READ "${WORKDIR}/${out_stem}.mesh.cookmeta" meta)
    set(${out} "${meta}" PARENT_SCOPE)
endfunction()

# Fails unless entry `index` of `meta` is mesh `mesh` primitive
# `primitive`, named `name` with material `material`, and records `key`
# (output or notImported) as `value`.
function(expect_entry meta index mesh primitive name material key value)
    foreach(field mesh primitive name material ${key})
        string(JSON got ERROR_VARIABLE err GET "${meta}" sourceContents
               ${index} ${field})
        if(err)
            message(FATAL_ERROR "entry ${index} has no ${field}:\n${meta}")
        endif()
        if(field STREQUAL key)
            set(want "${value}")
        else()
            set(want "${${field}}")
        endif()
        if(NOT got STREQUAL want)
            message(FATAL_ERROR
                "entry ${index} ${field} is '${got}', not '${want}':\n${meta}")
        endif()
    endforeach()
    if(key STREQUAL "output")
        set(other notImported)
    else()
        set(other output)
    endif()
    string(JSON got ERROR_VARIABLE err GET "${meta}" sourceContents ${index}
           ${other})
    if(NOT err)
        message(FATAL_ERROR "entry ${index} records ${other} as well:\n${meta}")
    endif()
endfunction()

set(not_selected "not selected, and Import All Primitives is off")

cook("${multi_name}" "${stem}" "\"importAllPrimitives\":true" meta)
string(JSON entries LENGTH "${meta}" sourceContents)
if(NOT entries EQUAL 4)
    message(FATAL_ERROR "${entries} entries, not 4:\n${meta}")
endif()
expect_entry("${meta}" 0 0 0 Body Skin output "${stem}.mesh")
expect_entry("${meta}" 1 0 1 Body Hair output "${stem}.Body_1.mesh")
expect_entry("${meta}" 2 1 0 Props Wood output "${stem}.Props_0.mesh")
expect_entry("${meta}" 3 1 1 Props Metal output "${stem}.Props_1.mesh")
string(JSON prefab GET "${meta}" modelPrefab)
if(NOT prefab STREQUAL "${stem}.prefab")
    message(FATAL_ERROR "modelPrefab is '${prefab}':\n${meta}")
endif()

cook("${multi_name}" "${stem}" "\"importAllPrimitives\":false" meta)
expect_entry("${meta}" 0 0 0 Body Skin output "${stem}.mesh")
expect_entry("${meta}" 1 0 1 Body Hair notImported "${not_selected}")
expect_entry("${meta}" 2 1 0 Props Wood notImported "${not_selected}")
expect_entry("${meta}" 3 1 1 Props Metal notImported "${not_selected}")
string(JSON prefab ERROR_VARIABLE err GET "${meta}" modelPrefab)
if(NOT err)
    message(FATAL_ERROR "a cook that wrote no prefab names '${prefab}'")
endif()

cook("${multi_name}" "${stem}"
     "\"meshIndex\":1,\"primitiveIndex\":1,\"importAllPrimitives\":false" meta)
expect_entry("${meta}" 0 0 0 Body Skin notImported "${not_selected}")
expect_entry("${meta}" 3 1 1 Props Metal output "${stem}.mesh")

cook("${single_name}" "${single_stem}" "" meta)
string(JSON contents ERROR_VARIABLE err GET "${meta}" sourceContents)
if(NOT err)
    message(FATAL_ERROR "a single-primitive source records contents:\n${meta}")
endif()
message(STATUS "the cook recorded what became of every primitive")

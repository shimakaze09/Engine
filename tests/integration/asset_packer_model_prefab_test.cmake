# Verifies the model prefab a cook under importSettings.importAllPrimitives
# writes (#1109) through the real packer, checking each through HOST, which
# instantiates it with the runtime's own instantiate_prefab:
# - model_hierarchy.gltf cooks to <stem>.prefab, named in the cook stamp as
#   a sub-asset, holding every node and primitive where the glTF puts them,
#   each primitive naming its cooked mesh and its material's factors;
# - --init-meta gives it no sidecar, since the stamp is its identity;
# - a cook from scratch writes the same bytes;
# - cooked as Z-up at half scale, every node is turned and scaled as its
#   mesh is;
# - character.gltf's skin joints are left out of its prefab;
# - under primitivesAsSections a node's mesh of several primitives is one
#   entity naming its mesh of sections and each section's material
#   sub-asset;
# - switched off, the prefab is retired with the other sub-assets.

foreach(var ASSET_PACKER HOST HIERARCHY_GLTF SKINNED_GLTF SKINNED_BIN WORKDIR)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

set(guid "3c9e7a10-5b2d-4f6e-8a1c-7d4b2e9f0a61")

# Copies `files` into a fresh `dir` and cooks its `name` to <stem>.mesh
# with `settings` in its sidecar.
function(cook dir name settings)
    get_filename_component(stem "${name}" NAME_WE)
    file(WRITE "${dir}/${name}.meta"
         "{\"schemaVersion\":1,\"guid\":\"${guid}\","
         "\"importSettings\":{${settings}}}\n")
    execute_process(
        COMMAND "${ASSET_PACKER}" "${dir}/${name}" "${dir}/${stem}.mesh"
        WORKING_DIRECTORY "${dir}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "cook of ${name} failed (${result}):\n${out}${err}")
    endif()
endfunction()

function(fresh dir)
    file(REMOVE_RECURSE "${dir}")
    file(MAKE_DIRECTORY "${dir}")
    foreach(source IN LISTS ARGN)
        file(COPY "${source}" DESTINATION "${dir}")
    endforeach()
endfunction()

function(check_prefab prefab mode)
    execute_process(
        COMMAND "${HOST}" "${prefab}" "${guid}" "${mode}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${prefab} (${mode}) is wrong:\n${out}${err}")
    endif()
endfunction()

set(all "\"importAllPrimitives\":true")

# Y-up, scale 1.
set(y "${WORKDIR}/y")
fresh("${y}" "${HIERARCHY_GLTF}")
cook("${y}" model_hierarchy.gltf "${all}")
set(prefab "${y}/model_hierarchy.prefab")
if(NOT EXISTS "${prefab}")
    message(FATAL_ERROR "no model prefab at ${prefab}")
endif()
file(READ "${y}/model_hierarchy.mesh.cookstamp" stamp)
string(REGEX MATCH "ASSET [0-9a-f]+ model_hierarchy\\.prefab" listed "${stamp}")
if(listed STREQUAL "")
    message(FATAL_ERROR "the stamp does not name the prefab as a sub-asset:\n"
        "${stamp}")
endif()
check_prefab("${prefab}" y)
message(STATUS "y: the prefab holds the hierarchy, meshes and materials")

# The identity migration leaves it alone: its identity is the stamp's.
execute_process(
    COMMAND "${ASSET_PACKER}" --init-meta "${y}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
if(NOT result EQUAL 0 OR EXISTS "${prefab}.meta")
    message(FATAL_ERROR "--init-meta gave the cooked prefab a sidecar "
        "(${result}):\n${out}${err}")
endif()
message(STATUS "init-meta: the cooked prefab gets no sidecar")

# From scratch: the same bytes.
file(READ "${prefab}" first)
set(again "${WORKDIR}/again")
fresh("${again}" "${HIERARCHY_GLTF}")
cook("${again}" model_hierarchy.gltf "${all}")
file(READ "${again}/model_hierarchy.prefab" second)
if(NOT first STREQUAL second)
    message(FATAL_ERROR "a cook from scratch wrote a different prefab")
endif()
message(STATUS "again: a cook from scratch writes the same prefab")

# Z-up at half scale.
set(z "${WORKDIR}/z")
fresh("${z}" "${HIERARCHY_GLTF}")
cook("${z}" model_hierarchy.gltf "${all},\"upAxis\":2,\"scaleFactor\":0.5")
check_prefab("${z}/model_hierarchy.prefab" z)
message(STATUS "z: every node is turned Y-up and scaled as its mesh is")

# Skinned: joints stay out.
set(skinned "${WORKDIR}/skinned")
fresh("${skinned}" "${SKINNED_GLTF}" "${SKINNED_BIN}")
cook("${skinned}" character.gltf "${all}")
check_prefab("${skinned}/character.prefab" skinned)
message(STATUS "skinned: the joints are not entities")

# Primitives as sections: a node's mesh of two primitives is one entity
# naming its mesh of sections, with its first section's material.
set(sections "${WORKDIR}/sections")
fresh("${sections}" "${HIERARCHY_GLTF}")
cook("${sections}" model_hierarchy.gltf "${all},\"primitivesAsSections\":true")
check_prefab("${sections}/model_hierarchy.prefab" sections)
foreach(material Red Wood Glass)
    if(NOT EXISTS "${sections}/model_hierarchy.${material}.mat")
        message(FATAL_ERROR "no material sub-asset for ${material}")
    endif()
endforeach()
message(STATUS "sections: a node's mesh of sections is one entity naming "
    "its sections' materials")

# Switched off: the prefab is retired.
cook("${y}" model_hierarchy.gltf "\"importAllPrimitives\":false")
if(EXISTS "${prefab}")
    message(FATAL_ERROR "the prefab survived importAllPrimitives switched off")
endif()
message(STATUS "off: the prefab is retired with the sub-assets")

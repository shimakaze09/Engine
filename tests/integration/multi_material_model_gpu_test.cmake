# Drives engine_integration_multi_material_model_gpu: cooks
# tests/data/three_materials.gltf with the real packer, as one mesh of
# sections with a material sub-asset per glTF material and a model prefab
# (importSettings.primitivesAsSections and importAllPrimitives), into the
# sample project's assets, where the GPU host's mount walk catalogues
# them; runs the host, which places the prefab and checks each section
# draws with its own material; and removes the cooked model again,
# whatever the host reported. The host's output is echoed so its
# "SKIPPED:" line reaches ctest.
#
# The host finds the sample project as tests/asset_root.h does, in the
# first directory upward from where it runs that holds both it and the
# engine content: the build tree's copy where the build has one, else the
# source tree's. This script picks the same one and runs the host there.

foreach(var ASSET_PACKER HOST SOURCE_GLTF BUILD_ROOT SOURCE_ROOT)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

set(workspace "${SOURCE_ROOT}")
if(EXISTS "${BUILD_ROOT}/samples/island/island.project" AND
   EXISTS "${BUILD_ROOT}/engine_assets/shaders/bgfx/shaders.manifest")
    set(workspace "${BUILD_ROOT}")
endif()
set(SAMPLE_ROOT "${workspace}/samples/island")
set(relative "assets/multi_material_test")
set(dir "${SAMPLE_ROOT}/${relative}")
file(REMOVE_RECURSE "${dir}")
file(MAKE_DIRECTORY "${dir}")
file(COPY "${SOURCE_GLTF}" DESTINATION "${dir}")
file(WRITE "${dir}/three_materials.gltf.meta"
     "{\"schemaVersion\":1,"
     "\"guid\":\"6d1f8a24-3c5b-4e7a-9b0d-2f4c6e8a1b3d\","
     "\"importSettings\":{\"primitivesAsSections\":true,"
     "\"importAllPrimitives\":true}}\n")

execute_process(
    COMMAND "${ASSET_PACKER}" "${relative}/three_materials.gltf"
            "${relative}/three_materials.mesh"
    WORKING_DIRECTORY "${SAMPLE_ROOT}"
    RESULT_VARIABLE cookResult
    OUTPUT_VARIABLE cookOutput
    ERROR_VARIABLE cookError)
if(NOT cookResult EQUAL 0)
    file(REMOVE_RECURSE "${dir}")
    message(FATAL_ERROR "the cook failed (${cookResult}):\n"
        "${cookOutput}${cookError}")
endif()

execute_process(
    COMMAND "${HOST}"
    WORKING_DIRECTORY "${workspace}"
    RESULT_VARIABLE hostResult
    OUTPUT_VARIABLE hostOutput
    ERROR_VARIABLE hostError)
file(REMOVE_RECURSE "${dir}")
message("${hostOutput}")
if(NOT hostResult EQUAL 0)
    message(FATAL_ERROR "the host failed (${hostResult}):\n${hostError}")
endif()

# Drives engine_integration_editor_surface_gpu: writes
# tests/data/soft_toon.surface into the sample project, not cooked, with an
# identity and a toon material naming it by that identity, where the GPU
# host's mount walk catalogues both, and an empty folder for the host to
# move the surface into; runs the host with ENGINE_ASSET_PACKER naming the
# build's packer; and removes the folder holding them all again, whatever
# the host reported. The host's output is echoed so its "SKIPPED:" line
# reaches ctest.
#
# The host finds the sample project as tests/asset_root.h does; this
# script picks the same one and runs the host there.

foreach(var ASSET_PACKER HOST SURFACE BUILD_ROOT SOURCE_ROOT)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

set(workspace "${SOURCE_ROOT}")
if(EXISTS "${BUILD_ROOT}/samples/island/island.project" AND
   EXISTS "${BUILD_ROOT}/engine_assets/shaders/bgfx/shaders.manifest")
    set(workspace "${BUILD_ROOT}")
endif()
set(dir "${workspace}/samples/island/assets/editor_surface_test")
set(guid "4f8b2d6c-9a1e-4c3f-8d5b-6e0a7c2f9b14")

file(REMOVE_RECURSE "${dir}")
file(MAKE_DIRECTORY "${dir}/fx" "${dir}/looks")
file(COPY_FILE "${SURFACE}" "${dir}/fx/soft_toon.surface")
file(WRITE "${dir}/fx/soft_toon.surface.meta"
     "{\"schemaVersion\":1,\"guid\":\"${guid}\"}\n")
file(WRITE "${dir}/tinted.mat"
     "{\n"
     "  \"version\": 4,\n"
     "  \"albedo\": [0.8, 0.8, 0.8],\n"
     "  \"emissive\": [0, 0, 0],\n"
     "  \"roughness\": 0.6,\n"
     "  \"metallic\": 0,\n"
     "  \"opacity\": 1,\n"
     "  \"shadingModel\": \"toon\",\n"
     "  \"alphaMode\": \"opaque\",\n"
     "  \"alphaCutoff\": 0.5,\n"
     "  \"uvTiling\": [1, 1],\n"
     "  \"uvOffset\": [0, 0],\n"
     "  \"program\": \"${guid}\"\n"
     "}\n")
file(WRITE "${dir}/tinted.mat.meta"
     "{\"schemaVersion\":1,\"guid\":\"b3d7e1a9-5c2f-4e8a-9b6d-1f4c8a0e3d72\"}\n")

execute_process(
    COMMAND ${CMAKE_COMMAND} -E env "ENGINE_ASSET_PACKER=${ASSET_PACKER}"
            "${HOST}"
    WORKING_DIRECTORY "${workspace}"
    RESULT_VARIABLE hostResult
    OUTPUT_VARIABLE hostOutput
    ERROR_VARIABLE hostError)
file(REMOVE_RECURSE "${dir}")
message("${hostOutput}")
if(NOT hostResult EQUAL 0)
    message(FATAL_ERROR "the host failed (${hostResult}):\n${hostError}")
endif()

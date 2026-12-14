# Drives engine_integration_surface_texture_gpu: cooks
# tests/data/ramp_toon.surface, which declares two textures, with the real
# packer and shaderc into the sample project, where the GPU host's mount
# walk catalogues it; runs the host, which writes the ramp images and the
# materials naming them, checks what each draws and removes them; and
# removes the surface again, whatever the host reported. The host's
# output is echoed so its "SKIPPED:" line reaches ctest.
#
# The host finds the sample project as tests/asset_root.h does; this
# script picks the same one and runs the host there.

foreach(var ASSET_PACKER SHADERC BGFX_INCLUDE ENGINE_SHADERS HOST SURFACE
            BUILD_ROOT SOURCE_ROOT)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

set(workspace "${SOURCE_ROOT}")
if(EXISTS "${BUILD_ROOT}/samples/island/island.project" AND
   EXISTS "${BUILD_ROOT}/engine_assets/shaders/bgfx/shaders.manifest")
    set(workspace "${BUILD_ROOT}")
endif()
set(dir "${workspace}/samples/island/assets/surface_texture_test")

file(REMOVE_RECURSE "${dir}")
file(MAKE_DIRECTORY "${dir}")
file(COPY_FILE "${SURFACE}" "${dir}/ramp_toon.surface")
file(WRITE "${dir}/ramp_toon.surface.meta"
     "{\"schemaVersion\":1,\"guid\":\"8d2f4b6a-1c3e-4a5b-9d7f-0e2c4a6b8d1f\"}\n")
execute_process(
    COMMAND "${ASSET_PACKER}" ramp_toon.surface
            bgfx/cooked/ramp_toon.surface.index
            --shaderc "${SHADERC}" --shader-include "${BGFX_INCLUDE}"
            --engine-shaders "${ENGINE_SHADERS}"
    WORKING_DIRECTORY "${dir}"
    RESULT_VARIABLE cookResult
    OUTPUT_VARIABLE cookOutput
    ERROR_VARIABLE cookError)
if(NOT cookResult EQUAL 0)
    file(REMOVE_RECURSE "${dir}")
    message(FATAL_ERROR "the cook of ${SURFACE} failed (${cookResult}):\n"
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

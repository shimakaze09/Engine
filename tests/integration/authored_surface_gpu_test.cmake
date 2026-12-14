# Drives engine_integration_authored_surface_gpu: cooks
# tests/data/soft_toon.surface with the real packer and shaderc, in the
# host's profiles, into the sample project's assets, where the GPU host's
# mount walk catalogues it; writes a toon material naming it as its
# program, with toon_example's albedo; runs the host, which checks that
# material draws through the surface rather than the toon preset; and
# removes the surface and the material again, whatever the host
# reported. The host's output is echoed so its "SKIPPED:" line reaches
# ctest.
#
# The host finds the sample project as tests/asset_root.h does, in the
# first directory upward from where it runs that holds both it and the
# engine content: the build tree's copy where the build has one, else the
# source tree's. This script picks the same one and runs the host there.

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
set(SAMPLE_ROOT "${workspace}/samples/island")
set(relative "assets/authored_surface_test")
set(dir "${SAMPLE_ROOT}/${relative}")
set(material "${SAMPLE_ROOT}/assets/materials/authored_surface_test.mat")
set(surfaceGuid "3e7a9c1b-5d2f-4a6e-8b0c-7f1d3e5a9c2b")

# Removes everything this script wrote into the sample project.
function(clean)
    file(REMOVE_RECURSE "${dir}")
    file(REMOVE "${material}" "${material}.meta")
endfunction()

clean()
file(MAKE_DIRECTORY "${dir}")
file(COPY "${SURFACE}" DESTINATION "${dir}")
get_filename_component(name "${SURFACE}" NAME)
file(WRITE "${dir}/${name}.meta"
     "{\"schemaVersion\":1,\"guid\":\"${surfaceGuid}\"}\n")
file(WRITE "${material}"
     "{\n"
     "  \"version\": 4,\n"
     "  \"albedo\": [0.85, 0.72, 0.62],\n"
     "  \"emissive\": [0, 0, 0],\n"
     "  \"roughness\": 0.6,\n"
     "  \"metallic\": 0,\n"
     "  \"opacity\": 1,\n"
     "  \"shadingModel\": \"toon\",\n"
     "  \"alphaMode\": \"opaque\",\n"
     "  \"alphaCutoff\": 0.5,\n"
     "  \"uvTiling\": [1, 1],\n"
     "  \"uvOffset\": [0, 0],\n"
     "  \"program\": \"${surfaceGuid}\"\n"
     "}\n")
file(WRITE "${material}.meta"
     "{\"schemaVersion\":1,\"guid\":\"9b4d6f8a-2c1e-4b3d-a5f7-1e9c3b5d7f0a\"}\n")

execute_process(
    COMMAND "${ASSET_PACKER}" "${relative}/${name}"
            "${relative}/bgfx/cooked/${name}.index"
            --shaderc "${SHADERC}" --shader-include "${BGFX_INCLUDE}"
            --engine-shaders "${ENGINE_SHADERS}"
    WORKING_DIRECTORY "${SAMPLE_ROOT}"
    RESULT_VARIABLE cookResult
    OUTPUT_VARIABLE cookOutput
    ERROR_VARIABLE cookError)
if(NOT cookResult EQUAL 0)
    clean()
    message(FATAL_ERROR "the cook failed (${cookResult}):\n"
        "${cookOutput}${cookError}")
endif()

execute_process(
    COMMAND "${HOST}"
    WORKING_DIRECTORY "${workspace}"
    RESULT_VARIABLE hostResult
    OUTPUT_VARIABLE hostOutput
    ERROR_VARIABLE hostError)
clean()
message("${hostOutput}")
if(NOT hostResult EQUAL 0)
    message(FATAL_ERROR "the host failed (${hostResult}):\n${hostError}")
endif()

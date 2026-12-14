# Drives engine_integration_authored_surface_gpu: cooks
# tests/data/soft_toon.surface with the real packer and shaderc, in the
# host's profiles, into the sample project's assets, where the GPU host's
# mount walk catalogues it, beside a second surface it leaves uncooked;
# writes a toon material naming each as its program, with toon_example's
# albedo, and a third naming the first with its terminator parameter
# moved; and cooks, in STAGING out of the project, the first surface
# with a warm shadow tone and the second as soft_toon, for the host to
# copy in as a recook. Runs the host, which checks each material draws
# as its surface's cook says before and after that recook, and removes
# the surfaces and the materials again, whatever the host reported. The
# host's output is echoed so its "SKIPPED:" line reaches ctest.
#
# The host finds the sample project as tests/asset_root.h does, in the
# first directory upward from where it runs that holds both it and the
# engine content: the build tree's copy where the build has one, else the
# source tree's. This script picks the same one and runs the host there.

foreach(var ASSET_PACKER SHADERC BGFX_INCLUDE ENGINE_SHADERS HOST SURFACE
            STAGING BUILD_ROOT SOURCE_ROOT)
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
set(materials "${SAMPLE_ROOT}/assets/materials")
set(liveGuid "3e7a9c1b-5d2f-4a6e-8b0c-7f1d3e5a9c2b")
set(lateGuid "5c9e1a3d-7f2b-4c6e-9a0d-1b3f5d7e9a4c")

# Removes everything this script wrote into the sample project.
function(clean)
    file(REMOVE_RECURSE "${dir}" "${STAGING}")
    foreach(name authored_surface_test authored_surface_late
                 authored_surface_tuned)
        file(REMOVE "${materials}/${name}.mat" "${materials}/${name}.mat.meta")
    endforeach()
endfunction()

# Writes `text` as surface `name` in `folder`, with identity `guid`.
function(write_surface folder name text guid)
    file(MAKE_DIRECTORY "${folder}")
    file(WRITE "${folder}/${name}" "${text}")
    file(WRITE "${folder}/${name}.meta"
         "{\"schemaVersion\":1,\"guid\":\"${guid}\"}\n")
endfunction()

# A toon material with toon_example's albedo naming program `guid`, and
# the "parameters" member `parameters` names, if any.
function(write_material name guid materialGuid parameters)
    file(WRITE "${materials}/${name}.mat"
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
         "  \"program\": \"${guid}\"${parameters}\n"
         "}\n")
    file(WRITE "${materials}/${name}.mat.meta"
         "{\"schemaVersion\":1,\"guid\":\"${materialGuid}\"}\n")
endfunction()

# Cooks surface `name` in `root` with the real packer and shaderc.
function(cook root name)
    execute_process(
        COMMAND "${ASSET_PACKER}" "${name}" "bgfx/cooked/${name}.index"
                --shaderc "${SHADERC}" --shader-include "${BGFX_INCLUDE}"
                --engine-shaders "${ENGINE_SHADERS}"
        WORKING_DIRECTORY "${root}"
        RESULT_VARIABLE cookResult
        OUTPUT_VARIABLE cookOutput
        ERROR_VARIABLE cookError)
    if(NOT cookResult EQUAL 0)
        clean()
        message(FATAL_ERROR "the cook of ${root}/${name} failed "
            "(${cookResult}):\n${cookOutput}${cookError}")
    endif()
endfunction()

clean()
file(READ "${SURFACE}" soft)
string(REPLACE "u_shadowTone, 0.4, 0.5, 1.0" "u_shadowTone, 1.0, 0.45, 0.3"
       warm "${soft}")
if(warm STREQUAL soft)
    message(FATAL_ERROR "${SURFACE} has no blue shadow tone to warm")
endif()
write_surface("${dir}" soft_toon.surface "${soft}" "${liveGuid}")
write_surface("${dir}" late_toon.surface "${soft}" "${lateGuid}")
write_surface("${STAGING}" soft_toon.surface "${warm}" "${liveGuid}")
write_surface("${STAGING}" late_toon.surface "${soft}" "${lateGuid}")
write_material(authored_surface_test "${liveGuid}"
               "9b4d6f8a-2c1e-4b3d-a5f7-1e9c3b5d7f0a" "")
write_material(authored_surface_late "${lateGuid}"
               "2d6f8b0c-4e1a-4c3e-b7d9-3a5c7e9b1d2f" "")
# The first surface again, with its terminator moved below NdotL 0.45.
write_material(authored_surface_tuned "${liveGuid}"
               "6a8c0e2b-3d5f-4a7c-9e1b-5f7a9c1e3b6d"
               ",\n  \"parameters\": {\"u_terminator\": 0.2}")
cook("${dir}" soft_toon.surface)
cook("${STAGING}" soft_toon.surface)
cook("${STAGING}" late_toon.surface)

execute_process(
    COMMAND "${HOST}" "${STAGING}/bgfx/cooked" "${dir}/bgfx/cooked"
    WORKING_DIRECTORY "${workspace}"
    RESULT_VARIABLE hostResult
    OUTPUT_VARIABLE hostOutput
    ERROR_VARIABLE hostError)
clean()
message("${hostOutput}")
if(NOT hostResult EQUAL 0)
    message(FATAL_ERROR "the host failed (${hostResult}):\n${hostError}")
endif()

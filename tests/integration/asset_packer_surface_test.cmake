# Verifies the authored surface cook (#644) through the real packer and
# shaderc on tests/data/soft_toon.surface:
# - it cooks the forward pass around the surface in the four variants a
#   shading program is asked for (default, PBR_FULL, SKINNED and both),
#   in each profile named, under bgfx/cooked/ beside it, behind an index
#   the cook stamp certifies, and a second run is up to date;
# - without the toolchain it refuses, naming the flags;
# - to any other output it refuses, naming where a surface cooks to;
# - a surface that does not compile fails the cook, naming the file, and
#   leaves the previous binaries as they were;
# - a new profile recooks.

foreach(var ASSET_PACKER SHADERC BGFX_INCLUDE ENGINE_SHADERS SURFACE WORKDIR)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${WORKDIR}/shaders")
file(COPY "${SURFACE}" DESTINATION "${WORKDIR}/shaders")
get_filename_component(name "${SURFACE}" NAME)
set(source "shaders/${name}")
set(index "shaders/bgfx/cooked/${name}.index")
file(WRITE "${WORKDIR}/${source}.meta"
     "{\"schemaVersion\":1,\"guid\":\"8a2c4e6f-1b3d-4f5a-9c7e-0d2b4f6a8c1e\"}\n")
set(toolchain --shaderc "${SHADERC}" --shader-include "${BGFX_INCLUDE}"
    --engine-shaders "${ENGINE_SHADERS}")

# Runs the packer from WORKDIR; sets out, err and code.
function(pack)
    execute_process(
        COMMAND "${ASSET_PACKER}" ${ARGN}
        WORKING_DIRECTORY "${WORKDIR}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error)
    set(out "${output}" PARENT_SCOPE)
    set(err "${error}" PARENT_SCOPE)
    set(code "${result}" PARENT_SCOPE)
endfunction()

function(expect text needle what)
    string(FIND "${text}" "${needle}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "${what}: no '${needle}' in:\n${text}")
    endif()
endfunction()

function(expect_code want what)
    if(NOT code EQUAL ${want})
        message(FATAL_ERROR "${what}: exit ${code}, not ${want}:\n${out}${err}")
    endif()
endfunction()

set(variants default PBR_FULL SKINNED PBR_FULL-SKINNED)

# Every binary of `profiles` is there and the stamp names it.
function(expect_binaries what)
    file(READ "${WORKDIR}/${index}.cookstamp" stamp)
    foreach(variant IN LISTS variants)
        foreach(profile IN LISTS ARGN)
            set(binary "${name}.${variant}.${profile}.bin")
            if(NOT EXISTS "${WORKDIR}/shaders/bgfx/cooked/${binary}")
                message(FATAL_ERROR "${what}: no ${binary}")
            endif()
            expect("${stamp}" "${binary}" "${what}: the stamp")
        endforeach()
    endforeach()
endfunction()

# Cooked in two profiles: eight binaries, an index and a stamp.
pack("${source}" "${index}" ${toolchain} --profiles spirv,glsl)
expect_code(0 "the cook")
expect_binaries("the cook" spirv glsl)
expect("${out}" "cooked surface: 8 binaries" "the summary")
file(READ "${WORKDIR}/${index}" listing)
expect("${listing}" "${name}.PBR_FULL-SKINNED.spirv.bin" "the index")
pack("${source}" "${index}" ${toolchain} --profiles spirv,glsl)
expect_code(0 "a second cook")
expect("${out}" "up-to-date" "a second cook")

# No toolchain, or the wrong output: refused, saying why.
pack("${source}" "${index}")
expect_code(9 "no toolchain")
expect("${err}" "--shaderc, --shader-include and --engine-shaders"
       "no toolchain")
pack("${source}" "shaders/soft_toon.out" ${toolchain} --profiles spirv,glsl)
expect_code(27 "a misplaced output")
expect("${err}" "a surface cooks to" "a misplaced output")

# A surface that does not compile keeps the previous binaries.
set(binary "${WORKDIR}/shaders/bgfx/cooked/${name}.default.spirv.bin")
file(SHA256 "${binary}" before)
file(APPEND "${WORKDIR}/${source}" "\nvec3 broken( {\n")
pack("${source}" "${index}" ${toolchain} --profiles spirv,glsl)
expect_code(28 "a broken surface")
expect("${err}" "the surface ${source} did not compile" "a broken surface")
file(SHA256 "${binary}" after)
if(NOT before STREQUAL after)
    message(FATAL_ERROR "a failed cook changed ${binary}")
endif()

# Fixed again, with a third profile: it recooks into all three.
file(COPY "${SURFACE}" DESTINATION "${WORKDIR}/shaders")
pack("${source}" "${index}" ${toolchain} --profiles spirv,glsl,essl)
expect_code(0 "a new profile")
expect_binaries("a new profile" spirv glsl essl)

file(REMOVE_RECURSE "${WORKDIR}")
message(STATUS "a surface cooks into the forward pass's variants")

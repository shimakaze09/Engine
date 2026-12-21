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
# - a new profile recooks;
# - moved, alone or in its folder, it takes its cooked set with it and is
#   up to date where it lands (#1604); renamed, it cooks again under the
#   new name given the toolchain, and without it nothing changes.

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
    get_filename_component(cooked "${WORKDIR}/${index}" DIRECTORY)
    foreach(variant IN LISTS variants)
        foreach(profile IN LISTS ARGN)
            set(binary "${name}.${variant}.${profile}.bin")
            if(NOT EXISTS "${cooked}/${binary}")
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

# Moved, the surface takes its cooked set from bgfx/cooked/ with it, and
# its stamp names the engine shaders from the new folder, one deeper, so
# the next cook is up to date. The folder it is in moves the same way.
set(profiles spirv,glsl,essl)
file(MAKE_DIRECTORY "${WORKDIR}/shaders/deep" "${WORKDIR}/shaders/outer")
pack(--move "${source}" "shaders/deep/${name}")
expect_code(0 "a move")
expect("${out}" "(16 files, no recook)" "a move")
if(EXISTS "${WORKDIR}/shaders/bgfx/cooked/${name}.index")
    message(FATAL_ERROR "a move left the cooked set behind")
endif()
set(source "shaders/deep/${name}")
set(index "shaders/deep/bgfx/cooked/${name}.index")
expect_binaries("a move" spirv glsl essl)
pack("${source}" "${index}" ${toolchain} --profiles ${profiles})
expect_code(0 "a cook after a move")
expect("${out}" "up-to-date" "a cook after a move")
pack(--move shaders/deep shaders/outer/deep)
expect_code(0 "a folder move")
set(source "shaders/outer/deep/${name}")
set(index "shaders/outer/deep/bgfx/cooked/${name}.index")
expect_binaries("a folder move" spirv glsl essl)
pack("${source}" "${index}" ${toolchain} --profiles ${profiles})
expect_code(0 "a cook after a folder move")
expect("${out}" "up-to-date" "a cook after a folder move")

# Renamed, it cooks again under the new name, which needs the toolchain:
# without it nothing changes; with it the old set goes, the new is up to
# date and the identity is kept.
set(folder "${WORKDIR}/shaders/outer/deep")
file(GLOB_RECURSE before_rename RELATIVE "${WORKDIR}" "${WORKDIR}/shaders/*")
file(READ "${folder}/${name}.meta" meta)
pack(--move "${source}" shaders/outer/deep/renamed.surface)
expect_code(33 "a rename without the toolchain")
expect("${err}" "did not cook under its new name" "a rename without the toolchain")
file(GLOB_RECURSE after_rename RELATIVE "${WORKDIR}" "${WORKDIR}/shaders/*")
if(NOT before_rename STREQUAL after_rename)
    message(FATAL_ERROR "a failed rename changed the tree:\n${after_rename}")
endif()
pack(--move "${source}" shaders/outer/deep/renamed.surface ${toolchain}
     --profiles ${profiles})
expect_code(0 "a rename")
expect("${out}" "1 cooked again" "a rename")
set(name renamed.surface)
set(source "shaders/outer/deep/${name}")
set(index "shaders/outer/deep/bgfx/cooked/${name}.index")
expect_binaries("a rename" spirv glsl essl)
file(GLOB left "${folder}/soft_toon*" "${folder}/bgfx/cooked/soft_toon*")
if(left)
    message(FATAL_ERROR "a rename left the old name behind: ${left}")
endif()
file(READ "${folder}/${name}.meta" renamed_meta)
if(NOT meta STREQUAL renamed_meta)
    message(FATAL_ERROR "a rename changed the sidecar")
endif()
pack("${source}" "${index}" ${toolchain} --profiles ${profiles})
expect_code(0 "a cook after a rename")
expect("${out}" "up-to-date" "a cook after a rename")

file(REMOVE_RECURSE "${WORKDIR}")
message(STATUS "a surface cooks into the forward pass's variants")

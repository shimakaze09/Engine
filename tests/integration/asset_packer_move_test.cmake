# Verifies `asset_packer --move` on the real binary: a source moves with
# its sidecar, thumbnails, cooked set and the parts its cook read that are
# no asset of their own (a glTF's buffer), and a folder moves whole, with
# every cook stamp byte for byte, its modification time kept, and the
# next cook of the moved source skipped as up to date, so a move costs no
# recook. A move that would split a stamp from a dependency it names
# relatively (an asset of its own the cook read, or a part without its
# source), move a cooked file without its source, rename, or overwrite is
# refused with nothing changed, and a copy that fails part way removes
# what it wrote and leaves the origin whole.
#
# Inputs: ASSET_PACKER; KIT_DIR, the committed island props (a glTF with
# its .bin and cooked set); GLB_DIR, the engine's own assets (a .glb with
# no dependency and its cooked set); WORKDIR (scratch; wiped first).

foreach(var ASSET_PACKER KIT_DIR GLB_DIR WORKDIR)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

file(REMOVE_RECURSE "${WORKDIR}")
set(assets "${WORKDIR}/assets")
file(MAKE_DIRECTORY "${assets}/props" "${assets}/other" "${assets}/single")
file(COPY "${KIT_DIR}/" DESTINATION "${assets}/props")
file(COPY "${KIT_DIR}.meta" DESTINATION "${assets}")
file(GLOB triangle_files "${GLB_DIR}/triangle.*")
file(COPY ${triangle_files} DESTINATION "${assets}/single")
file(GLOB triangle_thumbs "${GLB_DIR}/.thumbnails/triangle.*")
file(COPY ${triangle_thumbs} DESTINATION "${assets}/single/.thumbnails")

# Every file under the project, relative to it, sorted.
function(list_tree out_var)
    file(GLOB_RECURSE files LIST_DIRECTORIES false RELATIVE "${WORKDIR}"
        "${WORKDIR}/*")
    list(SORT files)
    set(${out_var} "${files}" PARENT_SCOPE)
endfunction()

# Runs the move and requires `expected_code`; the output lands in
# MOVE_OUTPUT.
function(run_move expected_code)
    execute_process(
        COMMAND "${ASSET_PACKER}" --move ${ARGN}
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
    )
    if(NOT code EQUAL expected_code)
        message(FATAL_ERROR "--move ${ARGN}: expected ${expected_code}, "
            "got ${code}: ${out}${err}")
    endif()
    set(MOVE_OUTPUT "${out}${err}" PARENT_SCOPE)
endfunction()

# A refusal changes nothing on disk and says why.
function(expect_refusal reason_regex)
    list_tree(before)
    run_move(30 ${ARGN})
    list_tree(after)
    if(NOT before STREQUAL after)
        message(FATAL_ERROR "a refused move changed the tree: ${ARGN}")
    endif()
    if(NOT MOVE_OUTPUT MATCHES "${reason_regex}")
        message(FATAL_ERROR "refusal of ${ARGN} did not say why: ${MOVE_OUTPUT}")
    endif()
endfunction()

# The cook of a moved source must be skipped: nothing about it changed.
function(expect_no_recook source output)
    execute_process(
        COMMAND "${ASSET_PACKER}" "${source}" "${output}"
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
    )
    if(NOT code EQUAL 0 OR NOT out MATCHES "asset up-to-date; skipped recook")
        message(FATAL_ERROR "the moved source recooked: ${out}${err}")
    endif()
endfunction()

# A file the cook read that is an asset of its own (it has a sidecar)
# stays where it is, so moving the source alone would break the cook.
file(WRITE "${assets}/props/crate.bin.meta" "an asset of its own")
expect_refusal("names [^\n]*crate\\.bin relative to itself"
    "${assets}/props/crate.gltf" "${assets}/other/crate.gltf")
file(REMOVE "${assets}/props/crate.bin.meta")
expect_refusal("names [^\n]*barrel\\.bin relative to itself"
    "${assets}/props/barrel.bin" "${assets}/other/barrel.bin")
expect_refusal("belongs to a source"
    "${assets}/single/triangle.mesh" "${assets}/other/triangle.mesh")
expect_refusal("belongs to a source"
    "${assets}/single/triangle.glb.meta" "${assets}/other/triangle.glb.meta")
expect_refusal("rename is a recook"
    "${assets}/single/triangle.glb" "${assets}/other/renamed.glb")
expect_refusal("already exists"
    "${assets}/single/triangle.glb" "${assets}/single/triangle.glb")
expect_refusal("into itself" "${assets}/props" "${assets}/props/inner")
expect_refusal("is not a folder"
    "${assets}/single/triangle.glb" "${assets}/missing/triangle.glb")

# A copy that fails part way: a file where the thumbnails folder must go
# stops the copy after the source, its sidecar and cooked files.
file(WRITE "${assets}/other/.thumbnails" "in the way")
list_tree(before_fault)
run_move(31 "${assets}/single/triangle.glb" "${assets}/other/triangle.glb")
list_tree(after_fault)
if(NOT before_fault STREQUAL after_fault)
    message(FATAL_ERROR "a failed move left a partial copy or lost the "
        "origin:\n  before: ${before_fault}\n  after:  ${after_fault}")
endif()
file(REMOVE "${assets}/other/.thumbnails")

# A source on its own: it, its sidecar, its thumbnails and its cooked set.
# file(COPY) kept the committed files' times, so a copy that did not keep
# them would show the time of the move instead.
file(READ "${assets}/single/triangle.mesh.cookstamp" glb_stamp)
file(TIMESTAMP "${assets}/single/triangle.mesh.cookstamp" glb_stamp_time "%s"
    UTC)
run_move(0 "${assets}/single/triangle.glb" "${assets}/other/triangle.glb")
foreach(name triangle.glb triangle.glb.meta triangle.mesh
        triangle.mesh.cookmeta triangle.mesh.cookstamp
        .thumbnails/triangle.mesh.png .thumbnails/triangle.mesh.checksum)
    if(NOT EXISTS "${assets}/other/${name}")
        message(FATAL_ERROR "the move did not carry ${name}")
    endif()
    if(EXISTS "${assets}/single/${name}")
        message(FATAL_ERROR "the move left ${name} behind")
    endif()
endforeach()
file(READ "${assets}/other/triangle.mesh.cookstamp" moved_glb_stamp)
if(NOT glb_stamp STREQUAL moved_glb_stamp)
    message(FATAL_ERROR "the move rewrote the cook stamp")
endif()
file(TIMESTAMP "${assets}/other/triangle.mesh.cookstamp" moved_stamp_time "%s"
    UTC)
if(NOT glb_stamp_time STREQUAL moved_stamp_time)
    message(FATAL_ERROR "the move changed the cook stamp's modification "
        "time (${glb_stamp_time} -> ${moved_stamp_time}), so a running "
        "editor would reload what did not change")
endif()
expect_no_recook("${assets}/other/triangle.glb" "${assets}/other/triangle.mesh")

# A source whose cook read a part with no identity of its own (a glTF's
# buffer) carries it, as the Assets panel shows it as part of the source.
run_move(0 "${assets}/props/barrel.gltf" "${assets}/other/barrel.gltf"
    --root "${assets}")
foreach(name barrel.gltf barrel.bin barrel.mesh barrel.mesh.cookstamp)
    if(NOT EXISTS "${assets}/other/${name}" OR EXISTS "${assets}/props/${name}")
        message(FATAL_ERROR "the move did not carry ${name}")
    endif()
endforeach()
expect_no_recook("${assets}/other/barrel.gltf" "${assets}/other/barrel.mesh")

# A folder: everything under it and its own sidecar, byte for byte.
file(GLOB_RECURSE kit_files LIST_DIRECTORIES false RELATIVE "${assets}/props"
    "${assets}/props/*")
list(SORT kit_files)
file(MAKE_DIRECTORY "${assets}/other/art")
run_move(0 "${assets}/props" "${assets}/other/art/props" --root "${assets}")
file(GLOB_RECURSE moved_files LIST_DIRECTORIES false
    RELATIVE "${assets}/other/art/props" "${assets}/other/art/props/*")
list(SORT moved_files)
if(NOT kit_files STREQUAL moved_files)
    message(FATAL_ERROR "the folder move changed what the folder holds")
endif()
foreach(rel ${kit_files})
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E compare_files
            "${KIT_DIR}/${rel}" "${assets}/other/art/props/${rel}"
        RESULT_VARIABLE same
    )
    if(NOT same EQUAL 0)
        message(FATAL_ERROR "the folder move changed ${rel}")
    endif()
endforeach()
if(EXISTS "${assets}/props" OR EXISTS "${assets}/props.meta"
   OR NOT EXISTS "${assets}/other/art/props.meta")
    message(FATAL_ERROR "the folder or its sidecar did not move")
endif()
expect_no_recook("${assets}/other/art/props/crate.gltf"
    "${assets}/other/art/props/crate.mesh")

file(REMOVE_RECURSE "${WORKDIR}")
message(STATUS "asset_packer --move: ok")

# Verifies what a cook makes of a model that was renamed outside the engine
# with its .meta, its cooked set staying as it was (#1637):
# - cooked again to the output it has, with settings that make more of it, it
#   keeps every identity: the mesh's, and for each new sub-asset, the model
#   prefab's mesh references among them, the one a cook under the source's own
#   name gives it, byte for byte;
# - the same for one whose old name began with its new one and a dot, whose
#   outputs could be read as named after either;
# - a second cook of it under any other name has none, since those are taken,
#   and changes nothing of the first;
# - `asset_packer --move` renames it once more with its cooked set, whatever
#   name that has, and leaves the second cook;
# - with a cooked set under each of two names the rename is refused, naming
#   both, until one is deleted;
# - renamed back to the name its cooked set kept, the model has that set again
#   as it was;
# - a picture left behind by a deleted asset of the new name refuses no rename,
#   of a texture or of a model, and is written over.
#
# Inputs: ASSET_PACKER; MULTI_GLTF, a self-contained glTF of 2 meshes x 2
# primitives, each its own material; WORKDIR (scratch; wiped first).

foreach(var ASSET_PACKER MULTI_GLTF WORKDIR)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

set(guid "3f1c7d52-94ab-4e08-b6d3-58a1c02e7f96")
set(dir "${WORKDIR}/project")
file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${dir}" "${WORKDIR}/fresh")

# Writes the model `stem` in `folder` with its sidecar and `settings`.
function(write_model folder stem settings)
    configure_file("${MULTI_GLTF}" "${folder}/${stem}.gltf" COPYONLY)
    file(WRITE "${folder}/${stem}.gltf.meta"
        "{\"schemaVersion\":1,\"guid\":\"${guid}\","
        "\"importSettings\":{${settings}}}\n")
endfunction()

# Cooks `folder`'s model `stem` to `output` there, with any further arguments.
function(cook folder stem output)
    execute_process(
        COMMAND "${ASSET_PACKER}" "${folder}/${stem}.gltf" "${folder}/${output}"
            ${ARGN}
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
    )
    if(NOT code EQUAL 0)
        message(FATAL_ERROR "${stem} -> ${output} failed (${code}): ${out}${err}")
    endif()
    if(out MATCHES "skipped recook")
        message(FATAL_ERROR "${stem} -> ${output} was not cooked: ${out}")
    endif()
endfunction()

# Renames the model and its sidecar as a file manager does.
function(rename_outside from to)
    file(RENAME "${dir}/${from}.gltf" "${dir}/${to}.gltf")
    file(RENAME "${dir}/${from}.gltf.meta" "${dir}/${to}.gltf.meta")
endfunction()

# The ASSET lines of the stamp of `output`, sorted, with the names' `stem`
# written as "*".
function(stamped_assets output stem out_var)
    file(STRINGS "${output}.cookstamp" lines REGEX "^ASSET ")
    list(TRANSFORM lines REPLACE " ${stem}\\." " *.")
    list(SORT lines)
    set(${out_var} "${lines}" PARENT_SCOPE)
endfunction()

# The project's files whose names start with `stem` and a dot, sorted.
function(files_of stem out_var)
    file(GLOB files LIST_DIRECTORIES false RELATIVE "${dir}"
        "${dir}/${stem}.*" "${dir}/.thumbnails/${stem}.*")
    list(SORT files)
    set(${out_var} "${files}" PARENT_SCOPE)
endfunction()

# Every file of the project, sorted, each with the hash of what it holds.
function(project_state out_var)
    file(GLOB_RECURSE files LIST_DIRECTORIES false RELATIVE "${dir}"
        "${dir}/*" "${dir}/.thumbnails/*")
    list(REMOVE_DUPLICATES files)
    list(SORT files)
    set(state "")
    foreach(file IN LISTS files)
        file(SHA256 "${dir}/${file}" hash)
        list(APPEND state "${file} ${hash}")
    endforeach()
    set(${out_var} "${state}" PARENT_SCOPE)
endfunction()

# Runs --move on the project's file `from` and requires `expected_code`; its
# output lands in MOVE_OUTPUT.
function(run_move_file expected_code from to)
    execute_process(
        COMMAND "${ASSET_PACKER}" --move "${dir}/${from}" "${dir}/${to}"
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err
    )
    if(NOT code EQUAL expected_code)
        message(FATAL_ERROR "--move ${from} ${to}: expected ${expected_code}, "
            "got ${code}: ${out}${err}")
    endif()
    set(MOVE_OUTPUT "${out}${err}" PARENT_SCOPE)
endfunction()

# run_move_file for the models `from` and `to`.
macro(run_move expected_code from to)
    run_move_file(${expected_code} "${from}.gltf" "${to}.gltf")
endmacro()

set(one_mesh "\"importAllPrimitives\":false")
set(whole "\"primitivesAsSections\":true")

# The first cook, then the rename and more to import.
write_model("${dir}" figure "${one_mesh}")
cook("${dir}" figure figure.mesh)
stamped_assets("${dir}/figure.mesh" figure first)
list(LENGTH first first_count)
if(NOT first_count EQUAL 1)
    message(FATAL_ERROR "the first cook has other assets than its mesh: "
        "${first}")
endif()
rename_outside(figure statue)
write_model("${dir}" statue "${whole}")
cook("${dir}" statue figure.mesh)

# What the same model makes under its own name.
write_model("${WORKDIR}/fresh" statue "${whole}")
cook("${WORKDIR}/fresh" statue statue.mesh)
stamped_assets("${WORKDIR}/fresh/statue.mesh" statue wanted)
stamped_assets("${dir}/figure.mesh" figure kept)
list(FIND kept "${first}" mesh_at)
if((NOT kept STREQUAL wanted) OR (mesh_at EQUAL -1)
   OR (NOT "${kept}" MATCHES " \\*\\.prefab")
   OR (NOT "${kept}" MATCHES " \\*\\.Skin\\.mat"))
    message(FATAL_ERROR "the renamed model's outputs have other identities:\n"
        "  first:  ${first}\n  kept:   ${kept}\n  wanted: ${wanted}")
endif()
foreach(name prefab Skin.mat Hair.mat Wood.mat)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E compare_files "${dir}/figure.${name}"
            "${WORKDIR}/fresh/statue.${name}"
        RESULT_VARIABLE differs
    )
    if(NOT differs EQUAL 0)
        message(FATAL_ERROR "figure.${name} is not what the model's own name "
            "gives")
    endif()
endforeach()

# A second cook under a name of its own.
cook("${dir}" statue spare.mesh)
stamped_assets("${dir}/spare.mesh" spare spare)
stamped_assets("${dir}/figure.mesh" figure after)
if(spare OR (NOT after STREQUAL kept))
    message(FATAL_ERROR "a second cook took an identity: '${spare}', leaving "
        "'${after}'")
endif()

# Renamed by the packer, the set takes the source's name at last.
files_of(spare spare_before)
run_move(0 statue bust)
files_of(figure left)
files_of(spare spare_after)
stamped_assets("${dir}/bust.mesh" bust moved)
if(left OR (NOT moved STREQUAL kept))
    message(FATAL_ERROR "the rename left '${left}' and identities\n"
        "  ${moved}\nfor\n  ${kept}\n${MOVE_OUTPUT}")
endif()
if((NOT spare_after STREQUAL spare_before) OR (NOT spare_after))
    message(FATAL_ERROR "the rename changed the second cook: "
        "'${spare_before}' -> '${spare_after}'")
endif()

# Two sets of one model: the one it had, and one by hand under its new name.
rename_outside(bust relief)
cook("${dir}" relief relief.mesh)
file(GLOB_RECURSE before LIST_DIRECTORIES false "${dir}/*")
run_move(30 relief medal)
file(GLOB_RECURSE after LIST_DIRECTORIES false "${dir}/*")
if(NOT before STREQUAL after)
    message(FATAL_ERROR "a refused rename changed the project")
endif()
foreach(name bust relief)
    if(NOT MOVE_OUTPUT MATCHES "/${name}\\.mesh [^\n]*both cooked from it")
        message(FATAL_ERROR "the refusal does not name ${name}.mesh: "
            "${MOVE_OUTPUT}")
    endif()
endforeach()
file(GLOB bust_set LIST_DIRECTORIES false "${dir}/bust.*"
    "${dir}/.thumbnails/bust.*")
file(REMOVE ${bust_set})
run_move(0 relief medal)
stamped_assets("${dir}/medal.mesh" medal last)
files_of(relief left)
if(left OR (NOT last STREQUAL kept))
    message(FATAL_ERROR "with one set left the rename left '${left}' and "
        "identities\n  ${last}\nfor\n  ${kept}")
endif()

# "medal.old.mesh" may be named after medal.old or after medal: the rename
# from the first name to the second keeps what it is, here and in the packer's
# own rename.
run_move(0 medal medal.old)
rename_outside(medal.old medal)
cook("${dir}" medal medal.old.mesh --force)
stamped_assets("${dir}/medal.old.mesh" "medal\\.old" shorter)
if(NOT shorter STREQUAL kept)
    message(FATAL_ERROR "the model whose name lost its end has identities\n"
        "  ${shorter}\nfor\n  ${kept}")
endif()
run_move(0 medal coin)
stamped_assets("${dir}/coin.mesh" coin renamed)
if(NOT renamed STREQUAL kept)
    message(FATAL_ERROR "renamed once more it has identities\n"
        "  ${renamed}\nfor\n  ${kept}")
endif()

# Cooked by hand to a name of that form, a source's outputs are named after
# the source, and stay so when they are cooked again.
cook("${dir}" coin coin.low.mesh)
stamped_assets("${dir}/coin.low.mesh" coin low)
cook("${dir}" coin coin.low.mesh --force)
stamped_assets("${dir}/coin.low.mesh" coin low_again)
if((NOT low MATCHES " \\*\\.low\\.mesh") OR (NOT low STREQUAL low_again))
    message(FATAL_ERROR "a cook to another name of the source has assets\n"
        "  ${low}\nand, cooked again,\n  ${low_again}")
endif()

# Renamed outside the engine and then back by the packer.
file(REMOVE_RECURSE "${dir}")
file(MAKE_DIRECTORY "${dir}")
write_model("${dir}" hero "${whole}")
cook("${dir}" hero hero.mesh)
project_state(cooked)
rename_outside(hero knight)
run_move(0 knight hero)
project_state(back)
if(NOT back STREQUAL cooked)
    message(FATAL_ERROR "renamed back, the project is not as it was:\n"
        "  ${cooked}\n  ${back}")
endif()

# The same with a set cooked by hand under the name between.
rename_outside(hero knight)
cook("${dir}" knight knight.mesh)
project_state(before)
run_move(30 knight hero)
project_state(after)
if(NOT before STREQUAL after)
    message(FATAL_ERROR "a refused rename back changed the project")
endif()
foreach(name hero knight)
    if(NOT MOVE_OUTPUT MATCHES "/${name}\\.mesh [^\n]*both cooked from it")
        message(FATAL_ERROR "the refusal does not name ${name}.mesh: "
            "${MOVE_OUTPUT}")
    endif()
endforeach()
file(GLOB knight_set LIST_DIRECTORIES false "${dir}/knight.*"
    "${dir}/.thumbnails/knight.*")
list(FILTER knight_set EXCLUDE REGEX "\\.gltf")
file(REMOVE ${knight_set})
run_move(0 knight hero)
project_state(back)
if(NOT back STREQUAL cooked)
    message(FATAL_ERROR "with the other set deleted, renamed back, the project "
        "is not as it was:\n  ${cooked}\n  ${back}")
endif()

# Pictures of assets that are gone, a model and a texture, where a rename puts
# its own.
file(SHA256 "${dir}/.thumbnails/hero.mesh.png" hero_picture)
foreach(name squire.mesh.png squire.mesh.checksum coin.png.png
        coin.png.checksum)
    file(WRITE "${dir}/.thumbnails/${name}" "of a deleted asset")
endforeach()
run_move(0 hero squire)
file(SHA256 "${dir}/.thumbnails/squire.mesh.png" squire_picture)
file(WRITE "${dir}/gold.png" "a texture")
file(WRITE "${dir}/gold.png.meta"
    "{\"schemaVersion\":1,\"guid\":\"7d20c4be-5b1f-4f0a-9c66-0e1b7a4d2f38\"}\n")
file(WRITE "${dir}/.thumbnails/gold.png.png" "its picture")
file(WRITE "${dir}/.thumbnails/gold.png.checksum" "its checksum")
run_move_file(0 gold.png coin.png)
file(READ "${dir}/.thumbnails/coin.png.png" coin_picture)
file(READ "${dir}/.thumbnails/coin.png.checksum" coin_checksum)
files_of(hero left_of_hero)
files_of(gold left_of_gold)
if((NOT squire_picture STREQUAL hero_picture)
   OR (NOT coin_picture STREQUAL "its picture")
   OR (NOT coin_checksum STREQUAL "its checksum")
   OR left_of_hero OR left_of_gold)
    message(FATAL_ERROR "the renamed assets do not have their own pictures: "
        "'${coin_picture}', '${coin_checksum}', ${squire_picture} for "
        "${hero_picture}; left: '${left_of_hero}' '${left_of_gold}'")
endif()

file(REMOVE_RECURSE "${WORKDIR}")
message(STATUS "a model renamed outside the engine: ok")

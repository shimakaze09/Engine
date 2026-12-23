# Verifies what a cook and a move make of a cooked model whose files did not all
# go together when it was renamed, copied or swapped outside the engine (#1637):
# - a material that kept its old name is brought along by the next cook, as its
#   author changed it; until then the packer's own rename is refused;
# - pictures that did, as they do in their hidden folder, do not keep it from
#   renaming the model;
# - an asset of the author's own that has the name one of its files would get
#   stays theirs through a cook of the model and a move of it, and can be moved
#   itself;
# - a copy of a model beside it, .meta and all, takes its own files along and
#   leaves the model's;
# - so do two models of which only the main files were swapped, with the parts
#   that kept their names;
# - a copy of a stamp alone goes along by itself, whatever files it lists;
# - a model cooked to a second name since it was renamed takes both sets along.
#
# Inputs: ASSET_PACKER; MULTI_GLTF, a self-contained glTF of 2 meshes x 2
# primitives, each its own material; WORKDIR (scratch; wiped first).

foreach(var ASSET_PACKER MULTI_GLTF WORKDIR)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/asset_packer_rename_functions.cmake")

set(project "${WORKDIR}/project")
set(asset_guid "5e2b8f07-31d6-4c9a-a7e4-0c6d93b1f258")
# The files of the model hero, its pictures included.
set(of_hero "^(\\.thumbnails/)?hero\\.")
set(own_text "{\n  \"version\": 4,\n  \"roughness\": 0.75\n}\n")

# Requires that `before`, a project_state, had files whose paths match
# `pattern`, and that the project has them now as they were.
function(require_untouched before pattern)
    project_state(after)
    foreach(state before after)
        list(FILTER ${state} INCLUDE REGEX "${pattern}")
    endforeach()
    if((NOT before) OR (NOT before STREQUAL after))
        message(FATAL_ERROR "files that are not the model's changed:\n"
            "  ${before}\n  ${after}\n${MOVE_OUTPUT}")
    endif()
endfunction()

# Requires that `dir` has no file whose name matches one of `ARGN` and a dot.
function(require_none)
    foreach(stem IN LISTS ARGN)
        files_of(${stem} left)
        if(left)
            message(FATAL_ERROR "'${left}' was left behind\n${MOVE_OUTPUT}")
        endif()
    endforeach()
endfunction()

# The material its author changed kept its old name.
start_renamed()
file(RENAME "${dir}/tank.Skin.mat" "${dir}/hero.Skin.mat")
project_state(before)
run_move(30 tank bust)
project_state(after)
if((NOT before STREQUAL after)
   OR (NOT MOVE_OUTPUT MATCHES "reimport tank\\.gltf before renaming it"))
    message(FATAL_ERROR "a rename that would part a material from its model is "
        "not refused: ${MOVE_OUTPUT}")
endif()
cook("${dir}" tank tank.mesh)
require_cooked(tank tank "${own_guid}" 1)
file(REMOVE "${dir}/hero.gltf" "${dir}/hero.gltf.meta")
require_none(hero)

# Only the pictures did.
start_renamed()
run_move(0 tank bust)
require_cooked(bust bust "${own_guid}" 1)
file(REMOVE "${dir}/hero.gltf" "${dir}/hero.gltf.meta")
require_none(hero tank)

# An asset of the author's own has the name of the model's Hair.
macro(start_beside_an_own_asset)
    start_renamed()
    file(WRITE "${dir}/tank.Hair.mat" "${own_text}")
    file(WRITE "${dir}/tank.Hair.mat.meta"
        "{\"schemaVersion\":1,\"guid\":\"${asset_guid}\"}\n")
    project_state(before)
endmacro()

start_beside_an_own_asset()
cook("${dir}" tank tank.mesh)
require_untouched("${before}" "^tank\\.Hair\\.")
file(STRINGS "${dir}/tank.mesh.cookstamp" hair REGEX " tank\\.Hair\\.mat$")
if(NOT hair STREQUAL "BLOCKED ${asset_guid} tank.Hair.mat")
    message(FATAL_ERROR "the cook records an asset of the author's own as "
        "'${hair}'")
endif()

start_beside_an_own_asset()
run_move(0 tank kit/tank)
require_untouched("${before}" "^tank\\.Hair\\.")
set(dir "${project}/kit")
cook("${dir}" tank tank.mesh)
require_cooked(tank tank "${own_guid}" 1)

start_beside_an_own_asset()
run_move_file(0 tank.Hair.mat kit/tank.Hair.mat)
require_none("tank\\.Hair")

# A copy of the model, its .meta and its set.
macro(start_with_a_copy)
    start_cooked()
    rename_set(hero twin COPY)
    project_state(before)
endmacro()

start_with_a_copy()
run_move(0 twin kit/twin)
require_untouched("${before}" "${of_hero}")
require_none(twin)
set(dir "${project}/kit")
cook("${dir}" twin twin.mesh)
require_cooked(twin twin "${own_guid}" 1)

start_with_a_copy()
run_move(0 twin bust)
require_untouched("${before}" "${of_hero}")
require_none(twin)
require_cooked(bust bust "${own_guid}" 1)

# Two models that have each other's names, their first meshes and stamps with
# them, while the second meshes and the materials kept theirs. The pictures of
# the second meshes are the same, so either may go.
macro(start_half_swapped)
    start_cooked()
    set(guid "${other_guid}")
    write_model("${dir}" tank "${whole},\"scaleFactor\":2.0")
    cook("${dir}" tank tank.mesh)
    foreach(name gltf gltf.meta mesh mesh.cookmeta mesh.cookstamp)
        file(RENAME "${dir}/hero.${name}" "${dir}/swapped")
        file(RENAME "${dir}/tank.${name}" "${dir}/hero.${name}")
        file(RENAME "${dir}/swapped" "${dir}/tank.${name}")
    endforeach()
    project_state(before)
endmacro()

foreach(to kit/hero bust)
    start_half_swapped()
    run_move(0 hero ${to})
    require_untouched("${before}" "^hero\\.Props\\.")
endforeach()

# Some program made a copy of the renamed set's stamp, which lists the names
# that another model's files have by now.
start_renamed()
configure_file("${dir}/tank.mesh.cookstamp"
    "${dir}/tank.mesh - Copy.cookstamp" COPYONLY)
cook("${dir}" hero hero.mesh)
project_state(before)
run_move(0 tank kit/tank)
require_untouched("${before}" "${of_hero}")
require_none(tank)

# A second cook since the rename, whose assets are others than the first one's.
start_cooked()
rename_set(hero tank)
cook("${dir}" tank tank.low.mesh)
files_of(tank.low second)
run_move(0 tank kit/tank)
require_none(tank hero)
set(dir "${project}/kit")
files_of(tank.low moved)
if((NOT second) OR (NOT moved STREQUAL second))
    message(FATAL_ERROR "the move took '${moved}' of '${second}'")
endif()
list(TRANSFORM moved PREPEND "${dir}/")
file(REMOVE ${moved})
cook("${dir}" tank tank.mesh)
require_cooked(tank tank "${own_guid}" 1)

file(REMOVE_RECURSE "${WORKDIR}")
message(STATUS "a cooked model whose files did not go together: ok")

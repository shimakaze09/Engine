# Verifies what a cook and a rename make of a model that was renamed outside the
# engine with everything it was cooked to, so that its stamp still has the names
# its files had (#1637), while another model has the old name:
# - cooked before the other or after it, it has every file it had and their
#   identities, one its author changed as they left it, and so has the other;
#   both are then up to date;
# - renamed once more, alone, it is cooked to the names its files have, and
#   keeps all of that;
# - `asset_packer --move` takes it to another folder, or gives it another name,
#   with what it was cooked to, and leaves the other's files;
# - a copy of all of it is left as it is by a rename of the model it was copied
#   from.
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
set(own_guid "3f1c7d52-94ab-4e08-b6d3-58a1c02e7f96")
set(other_guid "a64e0b91-2c7d-4f35-8e12-d90b5c7a3e48")
set(whole "\"primitivesAsSections\":true")
set(authored "{\n  \"version\": 4,\n  \"roughness\": 0.125\n}\n")

# Gives each file named after `from` in `dir` the name `to` there, or, with a
# third argument COPY, a copy of that name.
function(rename_set from to)
    file(GLOB files LIST_DIRECTORIES false RELATIVE "${dir}" "${dir}/${from}.*")
    foreach(file IN LISTS files)
        string(REGEX REPLACE "^${from}\\." "${to}." renamed "${file}")
        if("${ARGN}" STREQUAL "COPY")
            configure_file("${dir}/${file}" "${dir}/${renamed}" COPYONLY)
        else()
            file(RENAME "${dir}/${file}" "${dir}/${renamed}")
        endif()
    endforeach()
endfunction()

# The names after `stem` of what a cook made in `dir`, sorted.
function(cooked_names stem out_var)
    files_of(${stem} files)
    list(FILTER files EXCLUDE REGEX "\\.gltf")
    list(TRANSFORM files REPLACE "${stem}\\." "*.")
    set(${out_var} "${files}" PARENT_SCOPE)
endfunction()

# A project that holds a cooked model tank, renamed from hero with its set, whose
# material Skin its author changed, and the model hero, not cooked yet.
macro(start)
    file(REMOVE_RECURSE "${project}")
    file(MAKE_DIRECTORY "${project}")
    set(dir "${project}")
    set(guid "${own_guid}")
    write_model("${dir}" hero "${whole}")
    cook("${dir}" hero hero.mesh)
    cooked_names(hero cooked)
    stamped_assets("${dir}/hero.mesh" hero assets)
    file(WRITE "${dir}/hero.Skin.mat" "${authored}")
    rename_set(hero tank)
    set(guid "${other_guid}")
    write_model("${dir}" hero "${whole}")
endmacro()

# Requires that the cook of `source`, the model with the identity `identity`, to
# `stem`.mesh in `dir` made all that the first cook did, that its stamp is up to
# date, and that its material Skin is the author's when `edited` is true.
function(require_cooked source stem identity edited)
    cooked_names(${stem} names)
    stamped_assets("${dir}/${stem}.mesh" ${stem} stamped)
    file(STRINGS "${dir}/${stem}.mesh.cookstamp" from REGEX "^SOURCE_GUID ")
    file(READ "${dir}/${stem}.Skin.mat" skin)
    string(COMPARE EQUAL "${skin}" "${authored}" is_authored)
    if((NOT names STREQUAL cooked) OR (NOT stamped STREQUAL assets)
       OR (NOT from STREQUAL "SOURCE_GUID ${identity}")
       OR (NOT is_authored EQUAL edited))
        message(FATAL_ERROR "${stem}.mesh of ${source}.gltf is not whole:\n"
            "  ${from}, Skin the author's: ${is_authored}\n"
            "  ${names}\n  for\n  ${cooked}\n"
            "  ${stamped}\n  for\n  ${assets}")
    endif()
    execute_process(
        COMMAND "${ASSET_PACKER}" "${dir}/${source}.gltf" "${dir}/${stem}.mesh"
            --verify
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err)
    if((NOT code EQUAL 0) OR (NOT out MATCHES "skipped recook"))
        message(FATAL_ERROR "${stem}.mesh is not up to date (${code}): "
            "${out}${err}")
    endif()
endfunction()

foreach(order "tank;hero" "hero;tank")
    start()
    foreach(stem IN LISTS order)
        cook("${dir}" ${stem} ${stem}.mesh)
    endforeach()
    require_cooked(tank tank "${own_guid}" 1)
    require_cooked(hero hero "${other_guid}" 0)
endforeach()

# Its third name, which its files do not get by themselves.
start()
cook("${dir}" hero hero.mesh)
rename_outside(tank bust)
cook("${dir}" bust tank.mesh)
require_cooked(bust tank "${own_guid}" 1)
require_cooked(hero hero "${other_guid}" 0)

# Moved before another cook.
start()
cook("${dir}" hero hero.mesh)
file(MAKE_DIRECTORY "${dir}/kit")
run_move(0 tank kit/tank)
files_of(tank left)
require_cooked(hero hero "${other_guid}" 0)
set(dir "${project}/kit")
files_of(hero taken)
if(left OR taken)
    message(FATAL_ERROR "the move left '${left}' and took '${taken}'")
endif()
cook("${dir}" tank tank.mesh)
require_cooked(tank tank "${own_guid}" 1)

# Renamed by the packer before another cook, which is one.
start()
cook("${dir}" hero hero.mesh)
run_move(0 tank bust)
files_of(tank left)
if(left)
    message(FATAL_ERROR "the rename left '${left}'")
endif()
require_cooked(bust bust "${own_guid}" 1)
require_cooked(hero hero "${other_guid}" 0)

# A copy of all of it has its identity, and is not what a rename means.
cook("${dir}" hero hero.mesh --force)
rename_set(hero twin COPY)
project_state(before)
run_move(0 hero knight)
project_state(after)
list(FILTER before INCLUDE REGEX "^twin\\.")
list(FILTER after INCLUDE REGEX "^twin\\.")
if((NOT before) OR (NOT before STREQUAL after))
    message(FATAL_ERROR "the rename changed the copy:\n  ${before}\n  ${after}")
endif()
require_cooked(knight knight "${other_guid}" 0)

file(REMOVE_RECURSE "${WORKDIR}")
message(STATUS "a cooked model renamed whole outside the engine: ok")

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

foreach(order "tank;hero" "hero;tank")
    start_renamed()
    foreach(stem IN LISTS order)
        cook("${dir}" ${stem} ${stem}.mesh)
    endforeach()
    require_cooked(tank tank "${own_guid}" 1)
    require_cooked(hero hero "${other_guid}" 0)
endforeach()

# Its third name, which its files do not get by themselves.
start_renamed()
cook("${dir}" hero hero.mesh)
rename_outside(tank bust)
cook("${dir}" bust tank.mesh)
require_cooked(bust tank "${own_guid}" 1)
require_cooked(hero hero "${other_guid}" 0)

# Moved before another cook.
start_renamed()
cook("${dir}" hero hero.mesh)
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
start_renamed()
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

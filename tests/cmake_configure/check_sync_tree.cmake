# Checks cmake/sync_tree.cmake on a scratch tree: a sync copies every file
# of the source, dotfiles and nested folders included; a file deleted from
# the source is removed from the copy by the next sync; and a file only the
# copy holds, as one the editor wrote there, is kept through both.
#
#   cmake -DENGINE_SOURCE_DIR=<repo> -DWORK_DIR=<scratch> -P check_sync_tree.cmake

cmake_minimum_required(VERSION 3.28)

set(_source "${WORK_DIR}/source")
set(_dest "${WORK_DIR}/dest")
set(_manifest "${WORK_DIR}/tree.synced")
file(REMOVE_RECURSE "${WORK_DIR}")
file(WRITE "${_source}/kept.txt" "kept")
file(WRITE "${_source}/nested/deleted.lua" "deleted")
file(WRITE "${_source}/.hidden/thumb.png" "thumb")
file(WRITE "${_dest}/editor_made.scene" "editor")

function(sync)
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${_source}"
            "-DDEST_DIR=${_dest}" "-DMANIFEST=${_manifest}"
            -P "${ENGINE_SOURCE_DIR}/cmake/sync_tree.cmake"
        RESULT_VARIABLE _result)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "sync_tree failed: ${_result}")
    endif()
endfunction()

function(expect path present why)
    if(present AND NOT EXISTS "${_dest}/${path}")
        message(FATAL_ERROR "${why}: ${path} is missing")
    elseif(NOT present AND EXISTS "${_dest}/${path}")
        message(FATAL_ERROR "${why}: ${path} is still there")
    endif()
endfunction()

sync()
expect(kept.txt TRUE "a sync copies the source")
expect(nested/deleted.lua TRUE "a sync copies nested folders")
expect(.hidden/thumb.png TRUE "a sync copies dotfiles")
expect(editor_made.scene TRUE "a file only the copy holds is kept")

file(REMOVE "${_source}/nested/deleted.lua")
sync()
expect(nested/deleted.lua FALSE "a file deleted from the source is removed")
expect(kept.txt TRUE "the source's other files stay")
expect(editor_made.scene TRUE "a file only the copy holds is still kept")

file(REMOVE_RECURSE "${WORK_DIR}")
message(STATUS "sync_tree: ok")

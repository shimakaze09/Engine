# Mirrors a source tree into its build-tree copy: every file the source
# holds is copied over the copy's, and a file an earlier sync copied that
# the source no longer holds is removed, so a file deleted from the source
# does not linger in the build. A file only the copy holds (one the editor,
# a cook or a test wrote there) is never removed, because the manifest
# lists only what the source supplied.
#
#   cmake -DSOURCE_DIR=<dir> -DDEST_DIR=<dir> -DMANIFEST=<file>
#         -P sync_tree.cmake

cmake_minimum_required(VERSION 3.28)

foreach(_required SOURCE_DIR DEST_DIR MANIFEST)
    if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
        message(FATAL_ERROR "sync_tree: ${_required} is required")
    endif()
endforeach()
if(NOT IS_DIRECTORY "${SOURCE_DIR}")
    message(FATAL_ERROR "sync_tree: ${SOURCE_DIR} is not a directory")
endif()

file(GLOB_RECURSE _files LIST_DIRECTORIES false RELATIVE "${SOURCE_DIR}"
    "${SOURCE_DIR}/*")

# Before the copy, so a file the source moved within the tree is removed
# from its old place only.
if(EXISTS "${MANIFEST}")
    file(STRINGS "${MANIFEST}" _previous)
    foreach(_relative IN LISTS _previous)
        if(NOT _relative IN_LIST _files
                AND EXISTS "${DEST_DIR}/${_relative}"
                AND NOT IS_DIRECTORY "${DEST_DIR}/${_relative}")
            file(REMOVE "${DEST_DIR}/${_relative}")
            message(STATUS "sync_tree: removed ${_relative}, gone from the source")
        endif()
    endforeach()
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${SOURCE_DIR}" "${DEST_DIR}"
    RESULT_VARIABLE _copied)
if(NOT _copied EQUAL 0)
    message(FATAL_ERROR "sync_tree: copying ${SOURCE_DIR} failed")
endif()

# Written last: a failed copy keeps the previous manifest, so the next sync
# still knows what an earlier one supplied.
list(JOIN _files "\n" _manifest)
file(WRITE "${MANIFEST}.tmp" "${_manifest}\n")
file(RENAME "${MANIFEST}.tmp" "${MANIFEST}")

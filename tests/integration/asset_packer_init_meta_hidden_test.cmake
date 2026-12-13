# Verifies `asset_packer --init-meta` gives identities to exactly what the
# catalog's mount walk catalogues (#1401):
# - an ordinary script and its folder get sidecars;
# - a folder whose name ends in '~' (the project template's kind) gets no
#   sidecar, and neither does anything under it, however deep;
# - a dot-folder and a dot-file get none.
# On base the packer skipped only dot-names, so it wrote templates~.meta,
# templates~/empty.meta and a sidecar for every file in the template.
#
# Inputs: ASSET_PACKER, WORKDIR (recreated).

foreach(_var ASSET_PACKER WORKDIR)
    if(NOT DEFINED ${_var})
        message(FATAL_ERROR "${_var} not set")
    endif()
endforeach()

file(REMOVE_RECURSE "${WORKDIR}")
file(WRITE "${WORKDIR}/scripts/main.lua" "-- content\n")
file(WRITE "${WORKDIR}/templates~/empty/assets/main.lua" "-- template\n")
file(WRITE "${WORKDIR}/lib/Samples~/demo.lua" "-- sample\n")
file(WRITE "${WORKDIR}/.cache/cached.lua" "-- cache\n")
file(WRITE "${WORKDIR}/.hidden.lua" "-- dot-file\n")

execute_process(COMMAND "${ASSET_PACKER}" --init-meta "${WORKDIR}"
    RESULT_VARIABLE _code OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
if(NOT _code EQUAL 0)
    message(FATAL_ERROR "--init-meta failed (${_code}): ${_out}${_err}")
endif()

foreach(_expected scripts.meta scripts/main.lua.meta lib.meta)
    if(NOT EXISTS "${WORKDIR}/${_expected}")
        message(FATAL_ERROR "the content got no identity: ${_expected}")
    endif()
endforeach()

foreach(_absent
        templates~.meta templates~/empty.meta templates~/empty/assets.meta
        templates~/empty/assets/main.lua.meta lib/Samples~.meta
        lib/Samples~/demo.lua.meta .cache.meta .cache/cached.lua.meta
        .hidden.lua.meta)
    if(EXISTS "${WORKDIR}/${_absent}")
        message(FATAL_ERROR "a hidden path got a sidecar: ${_absent}")
    endif()
endforeach()

# And nothing else under a hidden path got one either.
file(GLOB_RECURSE _sidecars LIST_DIRECTORIES false RELATIVE "${WORKDIR}"
    "${WORKDIR}/*.meta")
foreach(_sidecar ${_sidecars})
    if(_sidecar MATCHES "~" OR _sidecar MATCHES "(^|/)\\.")
        message(FATAL_ERROR "a hidden path got a sidecar: ${_sidecar}")
    endif()
endforeach()

file(REMOVE_RECURSE "${WORKDIR}")
message(STATUS "asset_packer --init-meta hidden paths: ok")

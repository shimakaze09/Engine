# Verifies that a cook is up to date only under the identity its source has
# now (#1637), since the catalog knows what is cooked by the identity in its
# stamp: a source cooked before it had a sidecar is cooked again once it has
# one, and so is one given another identity, as a copy of a model whose
# copied sidecar was deleted is; each is up to date after that. One whose
# sidecar is gone keeps the identity it was cooked under.

if(NOT DEFINED ASSET_PACKER OR NOT DEFINED SRC_GLTF OR NOT DEFINED SRC_BIN
   OR NOT DEFINED WORKDIR)
    message(FATAL_ERROR "ASSET_PACKER, SRC_GLTF, SRC_BIN, WORKDIR required")
endif()

file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${WORKDIR}")
get_filename_component(gltf_name "${SRC_GLTF}" NAME)
get_filename_component(stem "${SRC_GLTF}" NAME_WE)
file(COPY "${SRC_GLTF}" "${SRC_BIN}" DESTINATION "${WORKDIR}")
set(input "${WORKDIR}/${gltf_name}")
set(output "${WORKDIR}/${stem}.mesh")

# Cooks the source; `skipped` says whether the run was to find it up to date.
function(cook what skipped)
    execute_process(
        COMMAND "${ASSET_PACKER}" "${input}" "${output}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE printed
        ERROR_VARIABLE failure
    )
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${what}: the cook failed: ${failure}")
    endif()
    if(printed MATCHES "asset up-to-date; skipped recook")
        set(was_skipped TRUE)
    else()
        set(was_skipped FALSE)
    endif()
    if(NOT was_skipped STREQUAL skipped)
        message(FATAL_ERROR
            "${what}: up to date is ${was_skipped}, not ${skipped}: ${printed}")
    endif()
endfunction()

# Gives every source below the work folder that has none an identity.
function(identify)
    execute_process(
        COMMAND "${ASSET_PACKER}" --init-meta "${WORKDIR}"
        RESULT_VARIABLE result
        OUTPUT_QUIET
        ERROR_VARIABLE failure
    )
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "--init-meta failed: ${failure}")
    endif()
endfunction()

# Fails unless the stamp records `guid`, "" for no identity at all.
function(expect_stamped what guid)
    file(STRINGS "${output}.cookstamp" line REGEX "^SOURCE_GUID ")
    string(REPLACE "SOURCE_GUID " "" stamped "${line}")
    if(NOT stamped STREQUAL guid)
        message(FATAL_ERROR
            "${what}: the stamp records '${stamped}', not '${guid}'")
    endif()
endfunction()

function(read_guid out_guid)
    file(READ "${input}.meta" meta)
    string(JSON guid GET "${meta}" guid)
    set(${out_guid} "${guid}" PARENT_SCOPE)
endfunction()

cook("a source without a sidecar" FALSE)
expect_stamped("a source without a sidecar" "")
cook("the same again" TRUE)

identify()
read_guid(first)
cook("a source that has an identity since" FALSE)
expect_stamped("a source that has an identity since" "${first}")
cook("the same again" TRUE)

file(REMOVE "${input}.meta")
cook("a source whose sidecar is gone" TRUE)
expect_stamped("a source whose sidecar is gone" "${first}")

identify()
read_guid(second)
if(second STREQUAL first)
    message(FATAL_ERROR "the second identity is the first: ${first}")
endif()
cook("a source with another identity" FALSE)
expect_stamped("a source with another identity" "${second}")
cook("the same again" TRUE)

file(REMOVE_RECURSE "${WORKDIR}")

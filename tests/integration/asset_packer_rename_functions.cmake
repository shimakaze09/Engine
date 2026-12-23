# Declares what the scripts share that rename a cooked model outside the engine
# and through the packer: writing a model and cooking it, renaming it as a file
# manager does, and telling what its stamp and the project hold. A script sets
# before it calls any of them: ASSET_PACKER and MULTI_GLTF, its inputs; `dir`,
# its project's folder; and `guid`, the identity of the models it writes.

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

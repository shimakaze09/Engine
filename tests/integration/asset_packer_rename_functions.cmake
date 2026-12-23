# Declares what the scripts share that rename a cooked model outside the engine
# and through the packer: writing a model and cooking it, renaming it as a file
# manager does, alone or with its cooked set, and telling what its stamp and the
# project hold. A script sets before it calls any of them: ASSET_PACKER and
# MULTI_GLTF, its inputs; and either `project`, the folder start_cooked and
# start_renamed make its project in, or `dir`, its project's folder, and `guid`,
# the identity of the models it writes.

# The identities of a model and of another; the settings that cook all there is
# of one, its meshes, materials and prefab; and a material that its author
# changed.
set(own_guid "3f1c7d52-94ab-4e08-b6d3-58a1c02e7f96")
set(other_guid "a64e0b91-2c7d-4f35-8e12-d90b5c7a3e48")
set(whole "\"primitivesAsSections\":true")
set(authored "{\n  \"version\": 4,\n  \"roughness\": 0.125\n}\n")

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

# Gives each file named after `from` in `dir` the name `to` there, or, with a
# third argument COPY, a copy of that name. What is in the hidden folder
# .thumbnails keeps the name it has.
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

# The names after `stem` of what a cook made in `dir`, sorted.
function(cooked_names stem out_var)
    files_of(${stem} files)
    list(FILTER files EXCLUDE REGEX "\\.gltf")
    list(TRANSFORM files REPLACE "${stem}\\." "*.")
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

# Makes a project that holds the cooked model hero, whose material Skin its
# author changed, and an empty folder kit. `cooked` and `assets` are the names
# and the identities of what the cook made.
macro(start_cooked)
    file(REMOVE_RECURSE "${project}")
    file(MAKE_DIRECTORY "${project}/kit")
    set(dir "${project}")
    set(guid "${own_guid}")
    write_model("${dir}" hero "${whole}")
    cook("${dir}" hero hero.mesh)
    cooked_names(hero cooked)
    stamped_assets("${dir}/hero.mesh" hero assets)
    file(WRITE "${dir}/hero.Skin.mat" "${authored}")
endmacro()

# start_cooked, then the model renamed to tank with its set, and another model
# hero, not cooked yet, in its place.
macro(start_renamed)
    start_cooked()
    rename_set(hero tank)
    set(guid "${other_guid}")
    write_model("${dir}" hero "${whole}")
endmacro()

# Requires that the cook of `source`, the model with the identity `identity`, to
# `stem`.mesh in `dir` made all that start_cooked's did, that its stamp is up to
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

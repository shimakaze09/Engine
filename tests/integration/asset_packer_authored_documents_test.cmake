# Verifies that a cook never replaces or removes a document an author wrote
# where one of its own goes, a glTF's material or its model prefab (#1644),
# through the real packer, and that the mesh beside a changed one still
# loads, through HOST, the runtime's own loader. On base the cook wrote
# over the author's file, or deleted it, and exited 0, and a material saved
# in the editor made its mesh refuse to load. The cases:
# - own_prefab: a prefab with a .meta of its own is kept, and is no output
#   of the cook, forced or not; once it is renamed the cook makes the
#   model's;
# - own_material: likewise a material, whatever it holds, and the model
#   prefab names it by the identity its .meta gives it now;
# - unlisted: a document no stamp lists and no .meta identifies (a lost
#   stamp, a file just copied in) is kept, and stands for the source's;
# - edited_material: a changed material outlives cooks that update the
#   others, its local id as it was, the mesh loading all along, and is
#   warned of once for each other one the source has for it;
# - edited_prefab: likewise the model prefab, which an unchanged one is not;
# - copied: one of the source's documents copied over another is the
#   author's;
# - reverted: given back its cooked bytes, it follows the source again, at
#   the next cook;
# - other_cooks: so does one an older cook wrote, beside the stamp of a
#   newer, one left by a cook whose stamp was put back to the one before,
#   and an unchanged one whose stamp is gone;
# - deleted: the mesh loads without it, and the next cook makes it again;
# - no_longer_made: a changed one is kept when the source stops making it,
#   and an unchanged one is retired;
# - line_endings: documents and a stamp checked out with CR LF ends are
#   the cook's own still;
# - renamed: a rename of the source carries the changed ones to the new
#   name, one the source no longer makes included, warns of one only when
#   the source has changed as well, makes a deleted one again, and leaves
#   all where they were, and nothing beside, when its cook fails;
# - stray_stamp: a copy of the stamp under another name is no second cook
#   for a rename to make;
# - moved: a move carries them with the stamp, and nothing cooks again;
# - own_stays: an asset of its own in a material's place stays where it is
#   when the source is renamed or moved, and the cook says that the model
#   uses the source's again;
# - hidden_name: a changed document of a source whose name starts with a
#   dot is kept like any other;
# - respelled: a material or a mesh the source renames by letter case alone
#   is one file where the file system reads both names as one, the author's
#   change kept, and two where it does not;
# - stopped: what a cook wrote before it failed is its own still, to the
#   next cook, a move and a rename, a document it was the first to make
#   included, and what its author changed after that is the author's;
# - undone: a cook that failed after it wrote the mesh runs again although
#   what it cooked for was undone, so the mesh loads again (#1647), and one
#   that failed before it wrote anything leaves the folder as it was;
# - other_schema: a stamp of another schema still tells which documents a
#   cook wrote, and one with no line that reads lets a changed one be kept;
# - damaged: a changed document whose own line is damaged is not retired,
#   and no cook starts while the stamp cannot be opened;
# - unwritable: a cook that cannot write one of its documents fails, and
#   leaves the stamp and a changed document as they were, and the next cook
#   finishes the work.
#
# Inputs: ASSET_PACKER; HOST, which loads a cooked mesh; MODEL_GLTF, two
# meshes with three materials in a node hierarchy, its buffer embedded;
# WORKDIR (scratch, wiped first); CASES (optional), which of them to run.

foreach(var ASSET_PACKER HOST MODEL_GLTF WORKDIR)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()
if(NOT DEFINED CASES)
    set(CASES own_prefab own_material unlisted edited_material edited_prefab
        copied reverted other_cooks deleted no_longer_made line_endings
        renamed stray_stamp moved own_stays hidden_name respelled stopped
        undone other_schema damaged unwritable)
endif()

set(source_guid "3c9e7a10-5b2d-4f6e-8a1c-7d4b2e9f0a61")
set(own_guid "0f1d5c2a-6b7e-4a39-9c84-51e2d7f6a803")
set(other_guid "6a2b9d41-0c5e-4f87-b3d2-18e7c9a4f506")
set(sections "\"importAllPrimitives\":true,\"primitivesAsSections\":true")
set(primitives "\"importAllPrimitives\":true,\"primitivesAsSections\":false")

function(write_settings dir settings)
    file(WRITE "${dir}/cart.gltf.meta"
         "{\"schemaVersion\":1,\"guid\":\"${source_guid}\","
         "\"importSettings\":{${settings}}}\n")
endfunction()

# A folder holding the source alone; `out_var` is its path.
function(fresh name out_var)
    set(dir "${WORKDIR}/${name}")
    file(REMOVE_RECURSE "${dir}")
    file(MAKE_DIRECTORY "${dir}")
    file(COPY_FILE "${MODEL_GLTF}" "${dir}/cart.gltf")
    write_settings("${dir}" "${sections}")
    set(${out_var} "${dir}" PARENT_SCOPE)
endfunction()

# Cooks <stem>.gltf to <stem>.mesh; sets cook_output and cook_error.
function(cook_named dir stem)
    execute_process(
        COMMAND "${ASSET_PACKER}" "${dir}/${stem}.gltf" "${dir}/${stem}.mesh"
                ${ARGN}
        WORKING_DIRECTORY "${dir}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "cook of ${stem}.gltf failed (${result}):\n"
            "${out}${err}")
    endif()
    set(cook_output "${out}" PARENT_SCOPE)
    set(cook_error "${err}" PARENT_SCOPE)
endfunction()

function(cook dir)
    cook_named("${dir}" cart ${ARGN})
    set(cook_output "${cook_output}" PARENT_SCOPE)
    set(cook_error "${cook_error}" PARENT_SCOPE)
endfunction()

# Cooks cart.gltf, which must fail with `code`; sets cook_error.
function(expect_cook_fails code dir)
    execute_process(
        COMMAND "${ASSET_PACKER}" "${dir}/cart.gltf" "${dir}/cart.mesh"
                ${ARGN}
        WORKING_DIRECTORY "${dir}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err)
    if(NOT result EQUAL code)
        message(FATAL_ERROR "cook of cart.gltf: expected ${code}, got "
            "${result}:\n${out}${err}")
    endif()
    set(cook_error "${err}" PARENT_SCOPE)
endfunction()

# The mesh loads through the runtime's loader; sets load_output.
function(expect_loads mesh what)
    execute_process(
        COMMAND "${HOST}" "${mesh}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${what}: the mesh does not load:\n${out}${err}")
    endif()
    set(load_output "${out}${err}" PARENT_SCOPE)
endfunction()

function(expect_match text regex what)
    if(NOT text MATCHES "${regex}")
        message(FATAL_ERROR "${what}: no match for '${regex}' in:\n${text}")
    endif()
endfunction()

function(expect_no_match text regex what)
    if(text MATCHES "${regex}")
        message(FATAL_ERROR "${what}: '${regex}' matches in:\n${text}")
    endif()
endfunction()

function(expect_file_match path regex what)
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "${what}: ${path} is missing")
    endif()
    file(READ "${path}" text)
    expect_match("${text}" "${regex}" "${what}")
endfunction()

function(expect_gone path what)
    if(EXISTS "${path}")
        message(FATAL_ERROR "${what}: ${path} is still there")
    endif()
endfunction()

# The file at `path` still holds the bytes hashed as `hash`.
function(expect_kept path hash what)
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "${what}: the author's ${path} was deleted")
    endif()
    file(SHA256 "${path}" now)
    if(NOT now STREQUAL hash)
        file(READ "${path}" text)
        message(FATAL_ERROR "${what}: the author's ${path} was replaced by:\n"
            "${text}")
    endif()
endfunction()

# Replaces `from`, which the file must hold once, with `to`.
function(edit path from to)
    file(READ "${path}" text)
    string(FIND "${text}" "${from}" first)
    string(FIND "${text}" "${from}" last REVERSE)
    if((first EQUAL -1) OR NOT (first EQUAL last))
        message(FATAL_ERROR "${path} does not hold '${from}' exactly once")
    endif()
    string(REPLACE "${from}" "${to}" text "${text}")
    file(WRITE "${path}" "${text}")
endfunction()

# An author's change to a cooked material and to the model prefab, each
# leaving the file's hash in the variable named.
function(edit_red path hash_var)
    edit("${path}" "\"roughness\": 0.75" "\"roughness\": 0.25")
    file(SHA256 "${path}" hash)
    set(${hash_var} "${hash}" PARENT_SCOPE)
endfunction()

function(edit_prefab path hash_var)
    edit("${path}" "\"name\": \"Lamp\"" "\"name\": \"Street Lamp\"")
    file(SHA256 "${path}" hash)
    set(${hash_var} "${hash}" PARENT_SCOPE)
endfunction()

# A change to one of the source's materials, by its roughness.
function(set_roughness dir from to)
    edit("${dir}/cart.gltf" "\"roughnessFactor\": ${from}\n"
         "\"roughnessFactor\": ${to}\n")
endfunction()

# The stamp's lines naming `file`: its OUTPUT and its ASSET; empty for a
# file it does not list.
function(stamp_lines stamp file out_var)
    string(REPLACE "." "\\." name "${file}")
    file(STRINGS "${stamp}" lines REGEX "^(OUTPUT|ASSET) [0-9a-f]+ ${name}$")
    set(${out_var} "${lines}" PARENT_SCOPE)
endfunction()

function(expect_listed stamp file what)
    stamp_lines("${stamp}" "${file}" lines)
    list(LENGTH lines count)
    if(NOT count EQUAL 2)
        message(FATAL_ERROR "${what}: the stamp does not list ${file} with a "
            "local id: '${lines}'")
    endif()
endfunction()

function(expect_not_listed stamp file what)
    stamp_lines("${stamp}" "${file}" lines)
    if(NOT lines STREQUAL "")
        message(FATAL_ERROR "${what}: the stamp lists ${file}: '${lines}'")
    endif()
endfunction()

# Writes a cook stamp with the LF line ends the packer gives it, whatever
# the platform's text files have.
function(write_stamp stamp text)
    file(CONFIGURE OUTPUT "${stamp}" CONTENT "${text}" @ONLY NEWLINE_STYLE LF)
endfunction()

# Every file under `dir` with its hash, to show that nothing changed.
function(tree_state dir out_var)
    file(GLOB_RECURSE files LIST_DIRECTORIES false RELATIVE "${dir}"
         "${dir}/*")
    list(SORT files)
    set(state "")
    foreach(file IN LISTS files)
        file(SHA256 "${dir}/${file}" hash)
        string(APPEND state "${hash} ${file}\n")
    endforeach()
    set(${out_var} "${state}" PARENT_SCOPE)
endfunction()

function(move expected_code from to)
    execute_process(
        COMMAND "${ASSET_PACKER}" --move "${from}" "${to}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err)
    if(NOT result EQUAL expected_code)
        message(FATAL_ERROR "--move ${from} ${to}: expected ${expected_code}, "
            "got ${result}:\n${out}${err}")
    endif()
    set(move_output "${out}${err}" PARENT_SCOPE)
endfunction()

# A document of the author's own at `path`: the packer never reads what is
# in it, only whether it is what a cook wrote.
function(author_document path hash_var)
    file(WRITE "${path}" "{\n  \"version\": 6,\n  \"note\": \"by hand\"\n}\n")
    file(SHA256 "${path}" hash)
    set(${hash_var} "${hash}" PARENT_SCOPE)
endfunction()

function(identify path guid)
    file(WRITE "${path}.meta"
         "{\"schemaVersion\":1,\"guid\":\"${guid}\"}\n")
endfunction()

function(case_own_prefab)
    fresh(own_prefab dir)
    author_document("${dir}/cart.prefab" authored)
    identify("${dir}/cart.prefab" "${own_guid}")
    cook("${dir}")
    expect_kept("${dir}/cart.prefab" "${authored}" "a first cook")
    expect_match("${cook_error}" "warning: [^\n]*cart\\.prefab"
                 "the cook says what it kept")
    expect_not_listed("${dir}/cart.mesh.cookstamp" cart.prefab
                      "an asset of its own is no output")
    file(READ "${dir}/cart.mesh.cookmeta" record)
    expect_no_match("${record}" "modelPrefab" "the model has no prefab")
    expect_loads("${dir}/cart.mesh" "beside the author's prefab")
    cook("${dir}")
    expect_match("${cook_output}" "asset up-to-date" "nothing has changed")
    cook("${dir}" --force)
    expect_kept("${dir}/cart.prefab" "${authored}" "a forced cook")

    # Out of the way, the model gets its prefab.
    file(RENAME "${dir}/cart.prefab" "${dir}/shop.prefab")
    file(RENAME "${dir}/cart.prefab.meta" "${dir}/shop.prefab.meta")
    cook("${dir}")
    expect_file_match("${dir}/cart.prefab" "\"name\": \"Lamp\""
                      "the model's prefab, once there is room")
    expect_listed("${dir}/cart.mesh.cookstamp" cart.prefab "the model's prefab")
    expect_file_match("${dir}/cart.mesh.cookmeta" "modelPrefab" "the record")
    expect_kept("${dir}/shop.prefab" "${authored}" "the renamed prefab")
    cook("${dir}")
    expect_match("${cook_output}" "asset up-to-date" "both are there")
endfunction()

function(case_own_material)
    fresh(own_material dir)
    author_document("${dir}/cart.Red.mat" authored)
    identify("${dir}/cart.Red.mat" "${own_guid}")
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${authored}" "a first cook")
    expect_match("${cook_error}" "warning: [^\n]*cart\\.Red\\.mat"
                 "the cook says what it kept")
    expect_not_listed("${dir}/cart.mesh.cookstamp" cart.Red.mat
                      "an asset of its own is no output")
    expect_listed("${dir}/cart.mesh.cookstamp" cart.Wood.mat "the others cook")
    expect_file_match("${dir}/cart.prefab" "\"material\": \"${own_guid}\""
                      "the model prefab names the author's material")
    cook("${dir}")
    expect_match("${cook_output}" "asset up-to-date" "nothing has changed")

    # Its .meta gives it another identity, which the prefab is to name.
    identify("${dir}/cart.Red.mat" "${other_guid}")
    cook("${dir}")
    expect_file_match("${dir}/cart.prefab" "\"material\": \"${other_guid}\""
                      "the model prefab follows the .meta")

    file(REMOVE "${dir}/cart.Red.mat" "${dir}/cart.Red.mat.meta")
    cook("${dir}")
    expect_file_match("${dir}/cart.Red.mat" "\"roughness\": 0.75"
                      "the source's material, once there is room")
    file(READ "${dir}/cart.prefab" prefab)
    expect_no_match("${prefab}" "${other_guid}"
                    "the model prefab names the source's material")

    # One that holds what the source makes is no less an asset of its own.
    file(COPY_FILE "${dir}/cart.Red.mat" "${WORKDIR}/Red.mat.keep")
    fresh(own_material dir)
    file(COPY_FILE "${WORKDIR}/Red.mat.keep" "${dir}/cart.Red.mat")
    identify("${dir}/cart.Red.mat" "${own_guid}")
    cook("${dir}")
    expect_not_listed("${dir}/cart.mesh.cookstamp" cart.Red.mat
                      "an asset of its own that holds the source's")
    expect_file_match("${dir}/cart.prefab" "\"material\": \"${own_guid}\""
                      "the model prefab names it")
endfunction()

function(case_unlisted)
    # A file just copied in, before anything gave it an identity.
    fresh(unlisted dir)
    author_document("${dir}/cart.prefab" authored)
    cook("${dir}")
    expect_kept("${dir}/cart.prefab" "${authored}" "a first cook")
    expect_match("${cook_error}" "warning: [^\n]*cart\\.prefab"
                 "the cook says what it kept")
    expect_listed("${dir}/cart.mesh.cookstamp" cart.prefab
                  "it stands for the model's prefab")
    set_roughness("${dir}" 0.125 0.5)
    cook("${dir}")
    expect_kept("${dir}/cart.prefab" "${authored}" "a later cook")

    # The stamp is lost, as in a clone that never committed it.
    fresh(unlisted dir)
    cook("${dir}")
    edit_red("${dir}/cart.Red.mat" red)
    file(READ "${dir}/cart.mesh.cookstamp" before)
    file(REMOVE "${dir}/cart.mesh.cookstamp")
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "a cook without its stamp")
    file(READ "${dir}/cart.mesh.cookstamp" after)
    if(NOT after STREQUAL before)
        message(FATAL_ERROR "the lost stamp came back different:\n${before}\n"
            "${after}")
    endif()
endfunction()

function(case_edited_material)
    fresh(edited_material dir)
    cook("${dir}")
    set(stamp "${dir}/cart.mesh.cookstamp")
    stamp_lines("${stamp}" cart.Red.mat listed)
    edit_red("${dir}/cart.Red.mat" red)
    expect_loads("${dir}/cart.mesh" "beside a changed material")
    expect_no_match("${load_output}" "cart\\.Red\\.mat"
                    "a changed material is no fault to report")
    foreach(flag "" --verify)
        cook("${dir}" ${flag})
        expect_match("${cook_output}" "asset up-to-date"
                     "a changed material is no reason to cook (${flag})")
    endforeach()

    # The source changes another material: nothing is kept from the author.
    set_roughness("${dir}" 0.125 0.5)
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "a cook of another material")
    expect_no_match("${cook_error}" "cart\\.Red\\.mat"
                    "the source's own is what it was, so no warning")
    expect_file_match("${dir}/cart.Glass.mat" "\"roughness\": 0.5"
                      "an unchanged material follows the source")
    expect_loads("${dir}/cart.mesh" "after that cook")

    # The source changes the one the author did: theirs stays, and the
    # cook says the source has another.
    set_roughness("${dir}" 0.75 0.875)
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "a cook of the same material")
    expect_match("${cook_error}" "warning: [^\n]*cart\\.Red\\.mat"
                 "the cook says the source has another")
    cook("${dir}" --force)
    expect_kept("${dir}/cart.Red.mat" "${red}" "a forced cook")
    expect_no_match("${cook_error}" "cart\\.Red\\.mat" "and says so once")
    expect_match("${cook_output}" "kept [^\n]*cart\\.Red\\.mat"
                 "but still names what it kept")
    stamp_lines("${stamp}" cart.Red.mat now)
    list(FILTER listed INCLUDE REGEX "^ASSET ")
    list(FILTER now INCLUDE REGEX "^ASSET ")
    if(NOT now STREQUAL listed)
        message(FATAL_ERROR "the changed material has another local id:\n"
            "${listed}\n${now}")
    endif()
    expect_loads("${dir}/cart.mesh" "after three cooks")

    set_roughness("${dir}" 0.875 0.625)
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "a cook of yet another")
    expect_match("${cook_error}" "warning: [^\n]*cart\\.Red\\.mat"
                 "which is news again")
endfunction()

function(case_edited_prefab)
    fresh(edited_prefab dir)
    cook("${dir}")
    file(SHA256 "${dir}/cart.prefab" cooked)
    set_roughness("${dir}" 0.75 0.875)
    cook("${dir}")
    file(SHA256 "${dir}/cart.prefab" recooked)
    if(recooked STREQUAL cooked)
        message(FATAL_ERROR "an unchanged model prefab does not follow the "
            "source")
    endif()

    edit_prefab("${dir}/cart.prefab" prefab)
    set_roughness("${dir}" 0.875 0.5)
    cook("${dir}")
    expect_kept("${dir}/cart.prefab" "${prefab}" "a cook of a changed source")
    expect_listed("${dir}/cart.mesh.cookstamp" cart.prefab "the kept prefab")
    expect_file_match("${dir}/cart.mesh.cookmeta"
                      "\"modelPrefab\":\"cart\\.prefab\""
                      "it is the model's prefab still")
    expect_loads("${dir}/cart.mesh" "beside a changed prefab")
endfunction()

function(case_copied)
    fresh(copied dir)
    cook("${dir}")
    file(COPY_FILE "${dir}/cart.Wood.mat" "${dir}/cart.Red.mat")
    file(SHA256 "${dir}/cart.Red.mat" copy)
    cook("${dir}" --force)
    set_roughness("${dir}" 0.75 0.875)
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${copy}" "the wood in place of the red")
endfunction()

function(case_reverted)
    fresh(reverted dir)
    cook("${dir}")
    file(COPY_FILE "${dir}/cart.Red.mat" "${dir}/cooked.keep")
    edit_red("${dir}/cart.Red.mat" red)
    set_roughness("${dir}" 0.75 0.875)
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "changed")
    file(COPY_FILE "${dir}/cooked.keep" "${dir}/cart.Red.mat")
    cook("${dir}")
    expect_file_match("${dir}/cart.Red.mat" "\"roughness\": 0.875"
                      "given back its cooked bytes")
    cook("${dir}")
    expect_match("${cook_output}" "asset up-to-date" "nothing has changed")
endfunction()

function(case_other_cooks)
    # A commit left one material out, so a checkout has an older one.
    fresh(other_cooks dir)
    cook("${dir}")
    file(COPY_FILE "${dir}/cart.Red.mat" "${WORKDIR}/Red.mat.keep")
    set_roughness("${dir}" 0.75 0.875)
    cook("${dir}")
    file(COPY_FILE "${WORKDIR}/Red.mat.keep" "${dir}/cart.Red.mat")
    cook("${dir}")
    expect_file_match("${dir}/cart.Red.mat" "\"roughness\": 0.875"
                      "a material an older cook wrote")
    expect_no_match("${cook_output}${cook_error}" "kept" "it is no author's")

    # The source gains a glass and is cooked; then all but that new file is
    # put back, as a stash does, and the source gains another glass.
    fresh(other_cooks dir)
    edit("${dir}/cart.gltf" "\"material\": 2" "\"material\": 1")
    cook("${dir}")
    expect_gone("${dir}/cart.Glass.mat" "nothing uses it yet")
    file(REMOVE_RECURSE "${WORKDIR}/tracked")
    file(COPY "${dir}/" DESTINATION "${WORKDIR}/tracked")
    file(COPY_FILE "${MODEL_GLTF}" "${dir}/cart.gltf")
    cook("${dir}")
    file(RENAME "${dir}/cart.Glass.mat" "${WORKDIR}/Glass.mat.keep")
    file(REMOVE_RECURSE "${dir}")
    file(COPY "${WORKDIR}/tracked/" DESTINATION "${dir}")
    file(RENAME "${WORKDIR}/Glass.mat.keep" "${dir}/cart.Glass.mat")
    file(COPY_FILE "${MODEL_GLTF}" "${dir}/cart.gltf")
    set_roughness("${dir}" 0.125 0.5)
    expect_not_listed("${dir}/cart.mesh.cookstamp" cart.Glass.mat "put back")
    cook("${dir}")
    expect_file_match("${dir}/cart.Glass.mat" "\"roughness\": 0.5"
                      "a material a discarded cook left")
    expect_no_match("${cook_output}${cook_error}" "kept" "it is no author's")

    fresh(other_cooks dir)
    cook("${dir}")
    edit_red("${dir}/cart.Red.mat" red)
    file(REMOVE "${dir}/cart.mesh.cookstamp")
    set_roughness("${dir}" 0.125 0.5)
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "changed, its stamp gone")
    expect_file_match("${dir}/cart.Glass.mat" "\"roughness\": 0.5"
                      "unchanged, its stamp gone")
endfunction()

function(case_deleted)
    fresh(deleted dir)
    cook("${dir}")
    edit_red("${dir}/cart.Red.mat" red)
    file(REMOVE "${dir}/cart.Red.mat" "${dir}/cart.prefab")
    expect_loads("${dir}/cart.mesh" "without two of its documents")
    expect_match("${load_output}" "cart\\.Red\\.mat" "the load names a missing one")
    cook("${dir}")
    expect_file_match("${dir}/cart.Red.mat" "\"roughness\": 0.75"
                      "the source's material again")
    expect_listed("${dir}/cart.mesh.cookstamp" cart.prefab "the prefab again")
endfunction()

function(case_no_longer_made)
    fresh(no_longer_made dir)
    cook("${dir}")
    edit_red("${dir}/cart.Red.mat" red)
    write_settings("${dir}" "${primitives}")
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "a cook that makes none")
    expect_gone("${dir}/cart.Wood.mat" "an unchanged material")
    expect_gone("${dir}/cart.Glass.mat" "an unchanged material")
    expect_listed("${dir}/cart.mesh.cookstamp" cart.Red.mat
                  "references to the kept material still resolve")
    set_roughness("${dir}" 0.125 0.5)
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "a second cook that makes none")
    write_settings("${dir}" "${sections}")
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "a cook that makes it again")
    expect_file_match("${dir}/cart.Glass.mat" "\"roughness\": 0.5"
                      "the others are made again")
endfunction()

# Rewrites the file at `path`, which holds no @, with CR LF line ends, as a
# checkout may.
function(to_crlf path)
    configure_file("${path}" "${path}.crlf" @ONLY NEWLINE_STYLE CRLF)
    file(RENAME "${path}.crlf" "${path}")
    file(READ "${path}" bytes HEX)
    if(NOT bytes MATCHES "0d0a")
        message(FATAL_ERROR "${path} did not take CR LF line ends")
    endif()
endfunction()

function(case_line_endings)
    fresh(line_endings dir)
    cook("${dir}")
    foreach(name cart.Red.mat cart.Wood.mat cart.Glass.mat cart.prefab
            cart.mesh.cookstamp)
        to_crlf("${dir}/${name}")
    endforeach()
    expect_loads("${dir}/cart.mesh" "after a checkout with CR LF")
    set_roughness("${dir}" 0.75 0.875)
    cook("${dir}")
    expect_file_match("${dir}/cart.Red.mat" "\"roughness\": 0.875"
                      "a material no author changed")
    expect_file_match("${dir}/cart.prefab" "\"roughness\": 0.875"
                      "a prefab no author changed")
    expect_no_match("${cook_output}${cook_error}" "kept" "nothing was changed")
endfunction()

# Renames cart.gltf, whose cook under the new name fails, which leaves
# every file as it was.
function(expect_rename_undone dir what)
    tree_state("${dir}" before)
    move(33 "${dir}/cart.gltf" "${dir}/wagon.gltf")
    tree_state("${dir}" after)
    if(NOT before STREQUAL after)
        message(FATAL_ERROR "a rename whose cook failed (${what}) changed the "
            "tree:\n${before}\n${after}")
    endif()
endfunction()

function(case_renamed)
    fresh(renamed dir)
    cook("${dir}")
    edit_red("${dir}/cart.Red.mat" red)
    edit_prefab("${dir}/cart.prefab" prefab)
    file(COPY_FILE "${dir}/cart.gltf" "${WORKDIR}/cart.gltf.keep")
    file(WRITE "${dir}/cart.gltf" "no glTF")
    expect_rename_undone("${dir}" "before it wrote anything")
    # Every file system refuses the name the glass's file has until it is
    # whole, and by then the others are written.
    file(COPY_FILE "${WORKDIR}/cart.gltf.keep" "${dir}/cart.gltf")
    string(REPEAT "x" 240 long_name)
    edit("${dir}/cart.gltf" "\"Glass\"" "\"${long_name}\"")
    edit("${dir}/cart.gltf" "\"Wood\"" "\"Oak\"")
    expect_rename_undone("${dir}" "after it wrote most files")
    file(COPY_FILE "${WORKDIR}/cart.gltf.keep" "${dir}/cart.gltf")

    move(0 "${dir}/cart.gltf" "${dir}/wagon.gltf")
    expect_no_match("${move_output}" "warning: kept" "a rename has no news")
    expect_kept("${dir}/wagon.Red.mat" "${red}" "the rename")
    expect_kept("${dir}/wagon.prefab" "${prefab}" "the rename")
    foreach(name wagon.Red.mat wagon.prefab wagon.Wood.mat)
        expect_listed("${dir}/wagon.mesh.cookstamp" "${name}" "the rename")
    endforeach()
    foreach(name Red.mat Wood.mat Glass.mat prefab mesh mesh.cookstamp)
        expect_gone("${dir}/cart.${name}" "the old name")
    endforeach()
    cook_named("${dir}" wagon --force)
    expect_kept("${dir}/wagon.Red.mat" "${red}" "a cook under the new name")

    fresh(renamed dir)
    cook("${dir}")
    edit_red("${dir}/cart.Red.mat" red)
    set_roughness("${dir}" 0.75 0.875)
    move(0 "${dir}/cart.gltf" "${dir}/wagon.gltf")
    expect_kept("${dir}/wagon.Red.mat" "${red}" "a rename after a change")
    expect_match("${move_output}" "warning: kept [^\n]*wagon\\.Red\\.mat"
                 "the source has another since its last cook")

    # A changed one the source no longer makes comes along with its local
    # id, by which references find it.
    fresh(renamed dir)
    cook("${dir}")
    edit_red("${dir}/cart.Red.mat" red)
    write_settings("${dir}" "${primitives}")
    cook("${dir}")
    stamp_lines("${dir}/cart.mesh.cookstamp" cart.Red.mat listed)
    string(REPLACE "cart.Red.mat" "wagon.Red.mat" listed "${listed}")
    move(0 "${dir}/cart.gltf" "${dir}/wagon.gltf")
    expect_kept("${dir}/wagon.Red.mat" "${red}" "a rename after that")
    stamp_lines("${dir}/wagon.mesh.cookstamp" wagon.Red.mat now)
    if(NOT now STREQUAL listed)
        message(FATAL_ERROR "the rename changed what the stamp says of the "
            "material:\n${listed}\n${now}")
    endif()
    expect_gone("${dir}/cart.Red.mat" "the old name")

    fresh(renamed dir)
    cook("${dir}")
    file(REMOVE "${dir}/cart.Red.mat")
    move(0 "${dir}/cart.gltf" "${dir}/wagon.gltf")
    expect_file_match("${dir}/wagon.Red.mat" "\"roughness\": 0.75"
                      "a deleted material, made again by the rename")
endfunction()

function(case_stray_stamp)
    # A program that syncs folders leaves such a copy.
    fresh(stray_stamp dir)
    cook("${dir}")
    set(stray "${dir}/cart.mesh (copy).cookstamp")
    file(COPY_FILE "${dir}/cart.mesh.cookstamp" "${stray}")
    file(SHA256 "${stray}" copy)
    file(STRINGS "${dir}/cart.prefab" before REGEX "\"mesh\": ")
    move(0 "${dir}/cart.gltf" "${dir}/wagon.gltf")
    expect_match("${move_output}" ", 1 cooked again" "one cook")
    expect_kept("${stray}" "${copy}" "the rename")
    file(STRINGS "${dir}/wagon.prefab" after REGEX "\"mesh\": ")
    if(before STREQUAL "" OR NOT before STREQUAL after)
        message(FATAL_ERROR "the prefab names other meshes since the rename:\n"
            "${before}\n${after}")
    endif()
endfunction()

function(case_moved)
    fresh(moved dir)
    file(MAKE_DIRECTORY "${dir}/shop")
    cook("${dir}")
    edit_red("${dir}/cart.Red.mat" red)
    edit_prefab("${dir}/cart.prefab" prefab)
    file(SHA256 "${dir}/cart.mesh.cookstamp" stamp)
    move(0 "${dir}/cart.gltf" "${dir}/shop/cart.gltf")
    expect_kept("${dir}/shop/cart.Red.mat" "${red}" "the move")
    expect_kept("${dir}/shop/cart.prefab" "${prefab}" "the move")
    expect_kept("${dir}/shop/cart.mesh.cookstamp" "${stamp}" "the move")
    cook("${dir}/shop")
    expect_match("${cook_output}" "asset up-to-date" "a move costs no cook")
endfunction()

function(case_own_stays)
    set(regex "warning: [^\n]*Red\\.mat is the source's again")
    foreach(to wagon shop/cart)
        fresh(own_stays dir)
        file(MAKE_DIRECTORY "${dir}/shop")
        author_document("${dir}/cart.Red.mat" authored)
        identify("${dir}/cart.Red.mat" "${own_guid}")
        cook("${dir}")
        move(0 "${dir}/cart.gltf" "${dir}/${to}.gltf")
        set(said "${move_output}")
        cook_named("${dir}" "${to}")
        expect_match("${said}${cook_error}" "${regex}" "the cook of ${to}")
        expect_kept("${dir}/cart.Red.mat" "${authored}" "gone to ${to}")
        expect_file_match("${dir}/${to}.Red.mat" "\"roughness\": 0.75"
                          "the source's")
        cook_named("${dir}" "${to}" --force)
        expect_no_match("${cook_error}" "${regex}" "it is said once")
    endforeach()
endfunction()

function(case_hidden_name)
    fresh(hidden_name dir)
    foreach(name cart.gltf cart.gltf.meta)
        file(RENAME "${dir}/${name}" "${dir}/.${name}")
    endforeach()
    cook_named("${dir}" .cart)
    edit_red("${dir}/.cart.Red.mat" red)
    edit("${dir}/.cart.gltf" "\"Red\"" "\"Blue\"")
    edit("${dir}/.cart.gltf" "\"Wood\"" "\"Oak\"")
    cook_named("${dir}" .cart)
    expect_kept("${dir}/.cart.Red.mat" "${red}" "the source makes it no more")
    expect_gone("${dir}/.cart.Wood.mat" "an unchanged one")
    expect_file_match("${dir}/.cart.Blue.mat" "\"roughness\": 0.75"
                      "what it makes instead")
endfunction()

# The names in the folder of the source's materials and second mesh.
function(expect_names dir names what)
    file(GLOB found LIST_DIRECTORIES false RELATIVE "${dir}"
         "${dir}/cart.*.mat" "${dir}/cart.*.mesh")
    list(SORT found)
    if(NOT found STREQUAL names)
        message(FATAL_ERROR "${what}: expected ${names}, found ${found}")
    endif()
endfunction()

function(case_respelled)
    fresh(respelled dir)
    file(WRITE "${dir}/probe" "")
    set(folds FALSE)
    if(EXISTS "${dir}/PROBE")
        set(folds TRUE)
    endif()
    file(REMOVE "${dir}/probe")
    message(STATUS "respelled: one file for both names: ${folds}")
    cook("${dir}")
    edit("${dir}/cart.gltf" "\"Red\"" "\"RED\"")
    edit("${dir}/cart.gltf" "\"name\": \"Crate\"" "\"name\": \"CRATE\"")
    cook("${dir}")
    expect_names("${dir}"
        "cart.CRATE.mesh;cart.Glass.mat;cart.RED.mat;cart.Wood.mat"
        "the source's new spelling")
    expect_listed("${dir}/cart.mesh.cookstamp" cart.RED.mat "respelled")
    expect_not_listed("${dir}/cart.mesh.cookstamp" cart.Red.mat "respelled")
    cook("${dir}")
    expect_match("${cook_output}" "asset up-to-date" "nothing has changed")
    expect_loads("${dir}/cart.mesh" "respelled")

    fresh(respelled dir)
    cook("${dir}")
    edit_red("${dir}/cart.Red.mat" red)
    edit("${dir}/cart.gltf" "\"Red\"" "\"RED\"")
    cook("${dir}")
    if(folds)
        expect_names("${dir}"
            "cart.Crate.mesh;cart.Glass.mat;cart.RED.mat;cart.Wood.mat"
            "the changed one is the same file")
        expect_kept("${dir}/cart.RED.mat" "${red}" "respelled by the source")
    else()
        expect_names("${dir}"
            "cart.Crate.mesh;cart.Glass.mat;cart.RED.mat;cart.Red.mat;cart.Wood.mat"
            "the changed one stays beside the source's")
        expect_kept("${dir}/cart.Red.mat" "${red}" "respelled by the source")
        expect_listed("${dir}/cart.mesh.cookstamp" cart.Red.mat "respelled")
    endif()
    expect_listed("${dir}/cart.mesh.cookstamp" cart.RED.mat "respelled")
    cook("${dir}")
    expect_match("${cook_output}" "asset up-to-date" "nothing has changed")
endfunction()

# A folder whose last cook wrote its documents and then failed: the stamp
# before it lists an output that no file can be, so is not to be retired.
# That cook's source calls its red material `red`, which only the journal
# names unless it is the name it had.
function(stopped_cook red out_var)
    fresh(stopped dir)
    cook("${dir}")
    file(READ "${dir}/cart.mesh.cookstamp" text)
    write_stamp("${dir}/cart.mesh.cookstamp"
                "${text}OUTPUT 0000000000000001 cart.Old.mesh\n")
    file(MAKE_DIRECTORY "${dir}/cart.Old.mesh")
    set_roughness("${dir}" 0.75 0.875)
    edit("${dir}/cart.gltf" "\"Red\"" "\"${red}\"")
    expect_cook_fails(18 "${dir}")
    file(REMOVE_RECURSE "${dir}/cart.Old.mesh")
    expect_file_match("${dir}/cart.${red}.mat" "\"roughness\": 0.875"
                      "the cook that stopped wrote it")
    set(${out_var} "${dir}" PARENT_SCOPE)
endfunction()

function(case_stopped)
    # The source is changed on, or back to what the stamp's cook read.
    foreach(roughness 0.5 0.75)
        stopped_cook(Red dir)
        set_roughness("${dir}" 0.875 ${roughness})
        cook("${dir}")
        expect_file_match("${dir}/cart.Red.mat" "\"roughness\": ${roughness}"
                          "a material no author changed")
        expect_file_match("${dir}/cart.prefab" "\"roughness\": ${roughness}"
                          "a prefab no author changed")
        expect_no_match("${cook_output}${cook_error}" "kept" "no author's")
        cook("${dir}")
        expect_match("${cook_output}" "asset up-to-date" "that cook finished")
    endforeach()

    stopped_cook(Red dir)
    edit("${dir}/cart.Red.mat" "\"roughness\": 0.875" "\"roughness\": 0.25")
    file(SHA256 "${dir}/cart.Red.mat" red)
    set_roughness("${dir}" 0.875 0.5)
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "changed after that cook")

    foreach(red Red Blue)
        stopped_cook(${red} dir)
        file(MAKE_DIRECTORY "${dir}/shop")
        move(0 "${dir}/cart.gltf" "${dir}/shop/cart.gltf")
        expect_gone("${dir}/cart.${red}.mat" "after the move")
        set_roughness("${dir}/shop" 0.875 0.5)
        cook("${dir}/shop")
        expect_file_match("${dir}/shop/cart.${red}.mat" "\"roughness\": 0.5"
                          "a material no author changed, moved")
    endforeach()

    stopped_cook(Blue dir)
    file(MAKE_DIRECTORY "${dir}/shop")
    edit("${dir}/cart.Blue.mat" "\"roughness\": 0.875" "\"roughness\": 0.25")
    file(SHA256 "${dir}/cart.Blue.mat" blue)
    move(0 "${dir}/cart.gltf" "${dir}/shop/cart.gltf")
    cook("${dir}/shop")
    expect_kept("${dir}/shop/cart.Blue.mat" "${blue}" "changed, then moved")

    stopped_cook(Red dir)
    set_roughness("${dir}" 0.875 0.5)
    move(0 "${dir}/cart.gltf" "${dir}/wagon.gltf")
    expect_file_match("${dir}/wagon.Red.mat" "\"roughness\": 0.5"
                      "a material no author changed, renamed")
    foreach(name cart.mesh.cookjournal wagon.mesh.cookjournal cart.Red.mat)
        expect_gone("${dir}/${name}" "after the rename")
    endforeach()
endfunction()

function(case_undone)
    fresh(undone dir)
    cook("${dir}")
    expect_loads("${dir}/cart.mesh" "before the cook that fails")
    write_settings("${dir}" "${sections},\"scaleFactor\":2.0")
    file(RENAME "${dir}/cart.prefab" "${dir}/prefab.keep")
    file(MAKE_DIRECTORY "${dir}/cart.prefab")
    expect_cook_fails(24 "${dir}")
    file(REMOVE_RECURSE "${dir}/cart.prefab")
    file(RENAME "${dir}/prefab.keep" "${dir}/cart.prefab")
    write_settings("${dir}" "${sections}")
    cook("${dir}")
    expect_loads("${dir}/cart.mesh" "the cook after its change was undone")
    cook("${dir}")
    expect_match("${cook_output}" "asset up-to-date" "that cook finished")

    file(WRITE "${dir}/cart.gltf" "no glTF")
    tree_state("${dir}" before)
    expect_cook_fails(2 "${dir}")
    tree_state("${dir}" after)
    if(NOT before STREQUAL after)
        message(FATAL_ERROR "a cook that could not read its source changed "
            "the tree:\n${before}\n${after}")
    endif()
endfunction()

function(case_other_schema)
    foreach(schema 4 99)
        fresh(other_schema dir)
        cook("${dir}")
        edit_red("${dir}/cart.Red.mat" red)
        set(stamp "${dir}/cart.mesh.cookstamp")
        file(READ "${stamp}" text)
        string(REGEX REPLACE "^SCHEMA [0-9]+" "SCHEMA ${schema}" text "${text}")
        write_stamp("${stamp}" "${text}")
        set_roughness("${dir}" 0.75 0.875)
        set_roughness("${dir}" 0.125 0.5)
        cook("${dir}")
        expect_kept("${dir}/cart.Red.mat" "${red}" "a stamp of schema ${schema}")
        expect_file_match("${dir}/cart.Glass.mat" "\"roughness\": 0.5"
                          "an unchanged material beside a stamp of schema ${schema}")
    endforeach()

    fresh(other_schema dir)
    cook("${dir}")
    edit_red("${dir}/cart.Red.mat" red)
    write_stamp("${dir}/cart.mesh.cookstamp"
        "SCHEMA 5\nOUTPUT nonsense\nOUTPUT 0000000000000001 ../cart.Red.mat\n")
    set_roughness("${dir}" 0.75 0.875)
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "a stamp with no such line")
    expect_listed("${dir}/cart.mesh.cookstamp" cart.Red.mat "the new stamp")
endfunction()

function(case_damaged)
    # Its line lost a digit of the hash, and the source stops making it.
    fresh(damaged dir)
    cook("${dir}")
    edit_red("${dir}/cart.Red.mat" red)
    set(stamp "${dir}/cart.mesh.cookstamp")
    file(READ "${stamp}" text)
    string(REGEX REPLACE "OUTPUT [0-9a-f]([0-9a-f]+ cart\\.Red\\.mat)"
           "OUTPUT \\1" damaged "${text}")
    if(damaged STREQUAL text)
        message(FATAL_ERROR "the stamp has no line to damage")
    endif()
    write_stamp("${stamp}" "${damaged}")
    write_settings("${dir}" "${primitives}")
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "a damaged line")

    # A folder has the stamp's name: nothing says what a cook wrote.
    file(REMOVE "${stamp}")
    file(MAKE_DIRECTORY "${stamp}")
    set_roughness("${dir}" 0.125 0.5)
    tree_state("${dir}" before)
    expect_cook_fails(10 "${dir}")
    expect_match("${cook_error}" "error: [^\n]*cart\\.mesh\\.cookstamp"
                 "the failure names the stamp")
    tree_state("${dir}" after)
    if(NOT before STREQUAL after)
        message(FATAL_ERROR "a cook that could not start changed the tree:\n"
            "${before}\n${after}")
    endif()
endfunction()

function(case_unwritable)
    fresh(unwritable dir)
    cook("${dir}")
    edit_red("${dir}/cart.Red.mat" red)
    file(SHA256 "${dir}/cart.mesh.cookstamp" stamp)
    foreach(pair "cart.Glass.mat 25" "cart.prefab 24")
        separate_arguments(pair)
        list(POP_FRONT pair name code)
        # A folder has the document's path: it is no file to compare, and
        # none can take its place.
        file(REMOVE "${dir}/${name}")
        file(MAKE_DIRECTORY "${dir}/${name}")
        expect_cook_fails(${code} "${dir}" --force)
        expect_match("${cook_error}" "error: [^\n]*${name}"
                     "the failure names it")
        expect_kept("${dir}/cart.Red.mat" "${red}" "a cook that failed")
        expect_kept("${dir}/cart.mesh.cookstamp" "${stamp}" "a cook that failed")
        file(REMOVE_RECURSE "${dir}/${name}")
    endforeach()
    cook("${dir}")
    expect_kept("${dir}/cart.Red.mat" "${red}" "the cook after it")
    expect_file_match("${dir}/cart.Glass.mat" "\"roughness\": 0.125"
                      "the cook after it")
    expect_file_match("${dir}/cart.prefab" "\"name\": \"Lamp\""
                      "the cook after it")
    expect_loads("${dir}/cart.mesh" "the cook after it")
endfunction()

file(REMOVE_RECURSE "${WORKDIR}")
file(MAKE_DIRECTORY "${WORKDIR}")
foreach(case IN LISTS CASES)
    cmake_language(CALL "case_${case}")
    message(STATUS "${case}: ok")
endforeach()

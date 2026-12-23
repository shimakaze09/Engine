# Verifies that a model cooked while an image it names is not there waits for
# it (#150): the stamp says that the image was looked for, so the model is up to
# date until the image comes, cooked again with it then, which gives its
# material the texture, and again without it once it is gone. The image is
# named percent-decoded, as the file on disk is. A model that waits for an
# image can still be moved, which costs no cook; one whose image has come since
# cannot be parted from it. A generator's manifest that lists the image does not
# keep the model from being cooked without it.
#
# Inputs: ASSET_PACKER; MULTI_GLTF, a glTF of four named materials with its
# buffer inline; WORKDIR (scratch; wiped first).

foreach(var ASSET_PACKER MULTI_GLTF WORKDIR)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "${var} is required")
    endif()
endforeach()

file(REMOVE_RECURSE "${WORKDIR}")
set(assets "${WORKDIR}/assets")
file(MAKE_DIRECTORY "${assets}/models" "${assets}/other")
set(image_guid "1c5b7d92-3f64-4e0a-8b1d-9a2c6e7f0d35")
set(awaited "DEP_HASH 0000000000000000 textures/skin tone.png")

# The model's first material samples an image in a folder beside it.
file(READ "${MULTI_GLTF}" document)
string(REPLACE "\"name\": \"Skin\""
    "\"name\": \"Skin\", \"pbrMetallicRoughness\": {\"baseColorTexture\": {\"index\": 0}}"
    document "${document}")
string(REPLACE "\"materials\":"
    "\"textures\": [{\"source\": 0}], \"images\": [{\"uri\": \"textures/skin%20tone.png\"}], \"materials\":"
    document "${document}")
file(WRITE "${assets}/models/hero.gltf" "${document}")
file(WRITE "${assets}/models/hero.gltf.meta"
    "{\"schemaVersion\": 1, \"guid\": \"6b0f2a57-8d1e-4c3a-9f6e-2d7b5c1e8a41\", \"importSettings\": {\"primitivesAsSections\": true}}\n")

# Cooks the model in `folder`, which must have to be done or, with `expected`
# "current", be found up to date.
function(cook folder expected)
    execute_process(
        COMMAND "${ASSET_PACKER}" "${folder}/hero.gltf" "${folder}/hero.mesh"
        RESULT_VARIABLE code
        OUTPUT_VARIABLE out
        ERROR_VARIABLE err)
    if(NOT code EQUAL 0)
        message(FATAL_ERROR "the cook failed (${code}): ${out}${err}")
    endif()
    set(found "cooked")
    if(out MATCHES "asset up-to-date; skipped recook")
        set(found "current")
    endif()
    if(NOT found STREQUAL expected)
        message(FATAL_ERROR
            "the model is ${found}, not ${expected}: ${out}${err}")
    endif()
endfunction()

# Requires that the stamp in `folder` does ("yes") or does not ("no") say that
# the image was not there, and that the material names it when it was.
function(expect_awaited folder expected)
    file(READ "${folder}/hero.mesh.cookstamp" stamp)
    file(READ "${folder}/hero.Skin.mat" material)
    string(FIND "${stamp}" "${awaited}\n" in_stamp)
    string(FIND "${material}" "${image_guid}" in_material)
    set(found "no")
    if(NOT in_stamp EQUAL -1)
        set(found "yes")
    endif()
    set(textured "yes")
    if(in_material EQUAL -1)
        set(textured "no")
    endif()
    if(NOT found STREQUAL expected OR textured STREQUAL expected)
        message(FATAL_ERROR "awaited ${found}, textured ${textured}, where "
            "awaited was to be ${expected}:\n${stamp}\n${material}")
    endif()
endfunction()

set(models "${assets}/models")
file(WRITE "${models}/textures/generated.manifest"
    "{\"schema\": 1, \"files\": {\"skin tone.png\": {\"bytes\": 8, \"fnv1a64\": \"0123456789abcdef\"}}}\n")
cook("${models}" cooked)
expect_awaited("${models}" yes)
cook("${models}" current)

# A move takes the model and what it waits for, by the same name from there.
execute_process(
    COMMAND "${ASSET_PACKER}" --move "${models}/hero.gltf"
        "${assets}/other/hero.gltf" --root "${assets}"
    RESULT_VARIABLE code
    OUTPUT_VARIABLE out
    ERROR_VARIABLE err)
if(NOT code EQUAL 0)
    message(FATAL_ERROR
        "a model that waits for an image did not move (${code}): ${out}${err}")
endif()
set(models "${assets}/other")
expect_awaited("${models}" yes)
cook("${models}" current)

# The image comes, as one an editor has given an identity. What it holds is
# nothing to this cook, which names it.
file(WRITE "${models}/textures/skin tone.png" "an image")
file(WRITE "${models}/textures/skin tone.png.meta"
    "{\"schemaVersion\": 1, \"guid\": \"${image_guid}\"}\n")
execute_process(
    COMMAND "${ASSET_PACKER}" --move "${models}/hero.gltf"
        "${assets}/models/hero.gltf" --root "${assets}"
    RESULT_VARIABLE code
    OUTPUT_QUIET
    ERROR_VARIABLE err)
if(code EQUAL 0 OR NOT err MATCHES "names [^\n]*skin tone\\.png relative to itself")
    message(FATAL_ERROR
        "a model was parted from the image it waited for (${code}): ${err}")
endif()
cook("${models}" cooked)
expect_awaited("${models}" no)
cook("${models}" current)

# And goes again.
file(REMOVE "${models}/textures/skin tone.png"
    "${models}/textures/skin tone.png.meta")
cook("${models}" cooked)
expect_awaited("${models}" yes)
cook("${models}" current)

file(REMOVE_RECURSE "${WORKDIR}")

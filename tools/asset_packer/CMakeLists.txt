# Configures tools build settings for the Engine repository.

engine_add_executable_target(asset_packer
    SOURCES
    main.cpp
    asset_move.cpp
    asset_move.h
    importer.cpp
    importer.h
    gltf_importer.cpp
    gltf_material_cook.cpp
    gltf_material_cook.h
    surface_importer.cpp
    surface_parameters.cpp
    surface_parameters.h
    model_prefab.cpp
    model_prefab.h
    stb_impl.cpp
    cook_stamp.cpp
    stale_outputs.cpp
    cooked_documents.cpp
    cooked_documents.h
    document_mark.cpp
    document_mark.h
    generated_manifest.cpp
    init_meta.cpp
    generated_manifest.h
    mesh_cook.cpp
    shader_compile.cpp
    shader_compile.h
    shader_cook.cpp
    shader_cook.h
    thumbnail_generate.cpp
    packer_shared.h
    animation_import.cpp
    anim_cook.cpp
    anim_cook.h
    animation_import.h
    cgltf_impl.cpp
    gltf_bounds.cpp
    gltf_bounds.h
    dependency_graph.cpp
    dependency_graph.h
    skeleton_import.cpp
    skeleton_import.h
    source_contents_record.cpp
    source_contents_record.h
    thumbnail_resample.cpp
    thumbnail_resample.h
    PRIVATE_INCLUDE_DIRS
    ${ENGINE_CGLTF_INCLUDE_DIR}
    ${ENGINE_STB_INCLUDE_DIR}
    PRIVATE_DEPS
    # The model prefab is written by the runtime's own prefab writer, so a
    # cooked prefab is exactly what the editor saves.
    engine_runtime
    # The glTF material cook writes through the renderer's own material
    # writer, so a cooked material is exactly what the editor saves.
    engine_renderer
    engine_content
    engine_core
    engine_physics
    engine_math
    # Beside the editor, which runs it to reimport a source.
    RUNTIME_OUTPUT_DIRECTORY
    "${CMAKE_BINARY_DIR}"
)

target_compile_definitions(asset_packer PRIVATE
    ENGINE_COOK_PLATFORM="${ENGINE_TARGET_PLATFORM}")

if(WIN32)
    target_compile_definitions(asset_packer PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# Configures the generic content/asset module: identity, metadata,
# streaming, staleness, and LRU bookkeeping with no renderer dependency.

engine_add_module_library(engine_content
    SOURCES
    src/asset_catalog.cpp
    src/asset_identification.cpp
    src/asset_identity.cpp
    src/asset_provenance.cpp
    src/asset_ref_json.cpp
    src/asset_references.cpp
    src/asset_reference_rewrite.cpp
    src/asset_sidecar.cpp
    src/content_signature.cpp
    src/cook_stamp_names.cpp
    src/copied_identities.cpp
    src/document_mark.cpp
    src/import_settings_resolve.cpp
    src/known_identities.cpp
    src/line_record.cpp
    src/project_document.cpp
    src/project_layers.cpp
    src/asset_request_queue.cpp
    src/asset_stale_check.cpp
    src/asset_streaming.cpp
    src/asset_type_table.cpp
    src/lru_cache.cpp
    src/asset_catalog_table.cpp
    src/asset_catalog_paths.cpp
    src/source_contents.cpp
    PUBLIC_INCLUDE_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    PUBLIC_DEPS
    engine_core
)

# Verifies tests behavior for the Engine test suite.

engine_add_test_executable(engine_unit_core_lifecycle
    SOURCES
    core_lifecycle_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_build_identity
    SOURCES
    build_identity_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_thread_spawn_rollback
    SOURCES
    thread_spawn_rollback_test.cpp
    PRIVATE_DEPS
    engine_core
    engine_content
)

engine_add_test_executable(engine_unit_status
    SOURCES
    status_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_foundation
    SOURCES
    smoke_test.cpp
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_command_line
    SOURCES
    command_line_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_project_data_guid
    SOURCES
    project_data_guid_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_log_file
    SOURCES
    log_file_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_logging_sink
    SOURCES
    logging_sink_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_logging_json
    SOURCES
    logging_json_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_job_handle_generation
    SOURCES
    job_handle_generation_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_frame_graph_order
    SOURCES
    frame_graph_order_test.cpp
    PRIVATE_DEPS
    engine_core
)
# 200 stress iterations × 1ms condvar granularity sits near CI's 120s default
# on loaded shared runners; headroom only, the contract is unchanged.
set_tests_properties(engine_unit_frame_graph_order PROPERTIES TIMEOUT 300)

engine_add_test_executable(engine_unit_job_ready_queue_capacity
    SOURCES
    job_ready_queue_capacity_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_job_graph_cycle
    SOURCES
    job_graph_cycle_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_job_wait_tls
    SOURCES
    job_wait_tls_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_job_wait_scope
    SOURCES
    job_wait_scope_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_job_system_exit
    SOURCES
    job_system_exit_test.cpp
    PRIVATE_DEPS
    engine_core
)
# A regression hangs in exit() rather than failing, so the timeout is the
# assertion: the process ends in well under a second when it passes.
set_tests_properties(engine_unit_job_system_exit PROPERTIES TIMEOUT 60)

engine_add_test_executable(engine_unit_sparse_set
    SOURCES
    sparse_set_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_fixed_hash_table
    SOURCES
    fixed_hash_table_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_fixed_ring
    SOURCES
    fixed_ring_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_rng
    SOURCES
    rng_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_timer_cadence
    SOURCES
    timer_cadence_test.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/timer_manager.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/include
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_string_util
    SOURCES
    string_util_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_math
    SOURCES
    math_test.cpp
    PRIVATE_DEPS
    engine_math
)

engine_add_test_executable(engine_unit_camera_lens
    SOURCES
    camera_lens_test.cpp
    PRIVATE_DEPS
    engine_math
)

engine_add_test_executable(engine_unit_transform_blend
    SOURCES
    transform_blend_test.cpp
    PRIVATE_DEPS
    engine_math
)

engine_add_test_executable(engine_unit_math_interpolation
    SOURCES
    math_interpolation_test.cpp
    PRIVATE_DEPS
    engine_math
)

engine_add_test_executable(engine_unit_math_quat_ops
    SOURCES
    math_quat_ops_test.cpp
    PRIVATE_DEPS
    engine_math
)

engine_add_test_executable(engine_unit_math_frustum
    SOURCES
    math_frustum_test.cpp
    PRIVATE_DEPS
    engine_math
)

engine_add_test_executable(engine_unit_scalar_determinism
    SOURCES
    scalar_determinism_test.cpp
    PRIVATE_DEPS
    engine_math
)

engine_add_test_executable(engine_unit_device_slot_table
    SOURCES
    device_slot_table_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
)

# Math SIMD/scalar parity: one battery built twice, once taking the SSE2
# paths the host provides and once forced scalar, compared line for line
# by script. On a host without SSE2 the script reports itself skipped.
engine_add_executable_target(engine_test_math_parity_native
    SOURCES
    math_parity_battery.cpp
    PRIVATE_DEPS
    engine_math
)
engine_add_executable_target(engine_test_math_parity_scalar
    SOURCES
    math_parity_battery.cpp
    PRIVATE_DEPS
    engine_math
    COMPILE_DEFINITIONS
    ENGINE_MATH_SSE2=0
)
add_test(
    NAME engine_unit_math_parity
    COMMAND ${CMAKE_COMMAND}
        "-DNATIVE=$<TARGET_FILE:engine_test_math_parity_native>"
        "-DSCALAR=$<TARGET_FILE:engine_test_math_parity_scalar>"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/math_parity_test.cmake
)
set_tests_properties(engine_unit_math_parity PROPERTIES
    LABELS unit
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# bgfx backend device suite (#138 Phases B/C): runs headlessly on
# bgfx's Noop renderer. When the build also cooks the proving shaders
# (tools on), the suite exercises cooked program linking against those
# binaries.
engine_add_test_executable(engine_unit_program_parameters
    SOURCES
    program_parameters_test.cpp
    ../fake_render_device.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_renderer
    engine_core
)

engine_add_test_executable(engine_unit_material_parameters
    SOURCES
    material_parameters_test.cpp
    ../fake_render_device.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_renderer
    engine_core
)

engine_add_test_executable(engine_unit_frame_pass
    SOURCES
    frame_pass_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_renderer
    engine_core
)

engine_add_test_executable(engine_unit_frame_pass_set
    SOURCES
    frame_pass_set_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_renderer
    engine_core
)

# The child engine_unit_process runs: one observable action per mode.
engine_add_executable_target(engine_test_process_child
    SOURCES
    process_child_main.cpp
)

engine_add_test_executable(engine_unit_process
    SOURCES
    process_test.cpp
    PRIVATE_DEPS
    engine_core
)
target_compile_definitions(engine_unit_process PRIVATE
    ENGINE_TEST_PROCESS_CHILD="$<TARGET_FILE:engine_test_process_child>")
add_dependencies(engine_unit_process engine_test_process_child)

engine_add_test_executable(engine_unit_bloom_chain_layout
    SOURCES
    bloom_chain_layout_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_renderer
    engine_core
)

engine_add_test_executable(engine_unit_dynamic_resolution
    SOURCES
    dynamic_resolution_test.cpp
    PRIVATE_DEPS
    engine_renderer
    engine_core
)

engine_add_test_executable(engine_unit_renderer_backend_select
    SOURCES
    renderer_backend_select_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_renderer
    engine_core
)

engine_add_test_executable(engine_unit_render_device_state
    SOURCES
    render_device_state_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_renderer
    engine_core
    bgfx
)

engine_add_test_executable(engine_unit_render_device_times
    SOURCES
    render_device_times_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_renderer
    engine_core
    bgfx
)

engine_add_test_executable(engine_unit_render_device_bgfx
    SOURCES
    render_device_bgfx_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_renderer
    engine_core
    bgfx
)
if(TARGET bgfx_shader_cook)
    target_compile_definitions(engine_unit_render_device_bgfx PRIVATE
        ENGINE_TEST_COOKED_SHADER_DIR="${ENGINE_ENGINE_ASSET_OUTPUT_DIR}/shaders/bgfx/cooked")
    add_dependencies(engine_unit_render_device_bgfx bgfx_shader_cook)

    # Shader cook lifecycle suite (#138 Phase C): drives the packer's
    # production CLI against a scratch copy of the shader sources.
    engine_add_test_executable(engine_unit_shader_cook
        SOURCES
        shader_cook_test.cpp
        PRIVATE_DEPS
        engine_core
    )
    target_compile_definitions(engine_unit_shader_cook PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_SHADERC="$<TARGET_FILE:shaderc>"
        ENGINE_TEST_SHADER_INCLUDE="${bgfx_SOURCE_DIR}/bgfx/src"
        ENGINE_TEST_SHADER_SOURCE_DIR="${ENGINE_ENGINE_ASSET_SOURCE_DIR}/shaders/bgfx")
    add_dependencies(engine_unit_shader_cook asset_packer shaderc)
    # The packer runs a compile on every hardware thread but one, which
    # ctest counts, so the suites beside it keep the rest of the machine.
    cmake_host_system_information(RESULT _engine_cook_processors
        QUERY NUMBER_OF_LOGICAL_CORES)
    if(_engine_cook_processors GREATER 3)
        math(EXPR _engine_cook_processors "${_engine_cook_processors} - 1")
    else()
        set(_engine_cook_processors 2)
    endif()
    set_tests_properties(engine_unit_shader_cook PROPERTIES
        TIMEOUT 300 PROCESSORS ${_engine_cook_processors})
endif()

if(TARGET asset_packer)
    # Records the argument vector the packer launches its shader compiler
    # with, so the cook's launch is observable without a real shaderc and
    # the suite runs on every lane, including those built without one.
    engine_add_executable_target(engine_test_fake_shaderc
        SOURCES
        fake_shaderc_main.cpp
    )

    engine_add_test_executable(engine_unit_shader_cook_argv
        SOURCES
        shader_cook_argv_test.cpp
        PRIVATE_DEPS
        engine_core
    )
    target_compile_definitions(engine_unit_shader_cook_argv PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_FAKE_SHADERC="$<TARGET_FILE:engine_test_fake_shaderc>")
    add_dependencies(engine_unit_shader_cook_argv asset_packer
        engine_test_fake_shaderc)

    engine_add_test_executable(engine_unit_shader_cook_transaction
        SOURCES
        shader_cook_transaction_test.cpp
        PRIVATE_DEPS
        engine_core
    )
    target_compile_definitions(engine_unit_shader_cook_transaction PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_FAKE_SHADERC="$<TARGET_FILE:engine_test_fake_shaderc>")
    add_dependencies(engine_unit_shader_cook_transaction asset_packer
        engine_test_fake_shaderc)

    engine_add_test_executable(engine_unit_shader_cook_parallel
        SOURCES
        shader_cook_parallel_test.cpp
        PRIVATE_DEPS
        engine_core
    )
    target_compile_definitions(engine_unit_shader_cook_parallel PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_FAKE_SHADERC="$<TARGET_FILE:engine_test_fake_shaderc>")
    add_dependencies(engine_unit_shader_cook_parallel asset_packer
        engine_test_fake_shaderc)

    engine_add_test_executable(engine_unit_shader_cook_paths
        SOURCES
        shader_cook_paths_test.cpp
        PRIVATE_DEPS
        engine_core
    )
    target_compile_definitions(engine_unit_shader_cook_paths PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_FAKE_SHADERC="$<TARGET_FILE:engine_test_fake_shaderc>")
    add_dependencies(engine_unit_shader_cook_paths asset_packer
        engine_test_fake_shaderc)
endif()

engine_add_test_executable(engine_unit_mesh_asset_layout
    SOURCES
    mesh_asset_layout_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_mesh_loader
    SOURCES
    mesh_loader_test.cpp
    ../fake_render_device.cpp
    ../fake_renderer_lifetime.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/mesh_loader.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_content
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_mesh_tex_coords
    SOURCES
    mesh_tex_coords_test.cpp
    ../fake_render_device.cpp
    ../fake_renderer_lifetime.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/mesh_loader.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/mesh_primitives.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_content
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_asset_check_capacity
    SOURCES
    asset_check_capacity_test.cpp
    PRIVATE_DEPS
    engine_content
    engine_core
)

engine_add_test_executable(engine_unit_asset_generation_check
    SOURCES
    asset_generation_check_test.cpp
    ../fake_render_device.cpp
    ../fake_renderer_lifetime.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/mesh_loader.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_content
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_content_metadata
    SOURCES
    content_metadata_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_type_table
    SOURCES
    asset_type_table_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_catalog
    SOURCES
    asset_catalog_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_catalog_cooked_documents
    SOURCES
    asset_catalog_cooked_documents_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_catalog_cook_outputs
    SOURCES
    asset_catalog_cook_outputs_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_catalog_relocate
    SOURCES
    asset_catalog_relocate_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_catalog_rewalk
    SOURCES
    asset_catalog_rewalk_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_catalog_renamed_cook
    SOURCES
    asset_catalog_renamed_cook_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_provenance
    SOURCES
    asset_provenance_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_identification
    SOURCES
    asset_identification_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_identification_copies
    SOURCES
    asset_identification_copies_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_line_record
    SOURCES
    line_record_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_known_identities
    SOURCES
    known_identities_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_copied_identities
    SOURCES
    copied_identities_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/content/src
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_content_signature
    SOURCES
    content_signature_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_document_mark
    SOURCES
    document_mark_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_cook_stamp_names
    SOURCES
    cook_stamp_names_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_content_walk
    SOURCES
    content_walk_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_type_query
    SOURCES
    asset_type_query_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_asset_identity
    SOURCES
    asset_identity_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_sidecar
    SOURCES
    asset_sidecar_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_sidecar_guid
    SOURCES
    asset_sidecar_guid_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_source_contents
    SOURCES
    source_contents_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_references
    SOURCES
    asset_references_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_import_settings_resolve
    SOURCES
    import_settings_resolve_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_project_document
    SOURCES
    project_document_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_content_asset_queue
    SOURCES
    content_asset_queue_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_asset_database
    SOURCES
    asset_database_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_unit_asset_manager
    SOURCES
    asset_manager_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_unit_physics
    SOURCES
    physics_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_physics_wake
    SOURCES
    physics_wake_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_physics_broadphase
    SOURCES
    physics_broadphase_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_collider_geometry
    SOURCES
    collider_geometry_test.cpp
    PRIVATE_DEPS
    engine_physics
)

engine_add_test_executable(engine_unit_physics_hierarchy_collision
    SOURCES
    physics_hierarchy_collision_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_collision_frame_events
    SOURCES
    collision_frame_events_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_physics_trigger
    SOURCES
    physics_trigger_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_capsule_contact_stability
    SOURCES
    capsule_contact_stability_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_physics_rest
    SOURCES
    physics_rest_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_animation
    SOURCES
    animation_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_math
)

engine_add_test_executable(engine_unit_frame_pacing
    SOURCES
    frame_pacing_test.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/frame_pacing.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
)

engine_add_test_executable(engine_unit_frame_rate_window
    SOURCES
    frame_rate_window_test.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/frame_rate_window.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_draw_kind_scan
    SOURCES
    draw_kind_scan_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_pipeline_warmup
    SOURCES
    pipeline_warmup_test.cpp
    ../fake_render_device.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_warmup_draws
    SOURCES
    warmup_draws_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_world_transform_history
    SOURCES
    world_transform_history_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_save_data
    SOURCES
    save_data_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_core
)

# Every engine file entry point opens a path holding CJK and accented
# characters; on Windows this is what the UTF-8 code-page manifest fixes.
engine_add_test_executable(engine_unit_unicode_path
    SOURCES
    unicode_path_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_core
    LABELS
    unit
)

engine_add_test_executable(engine_unit_physics_world_view
    SOURCES
    physics_world_view_test.cpp
    PRIVATE_DEPS
    engine_physics
)

engine_add_test_executable(engine_unit_reflect
    SOURCES
    reflect_test.cpp
    PRIVATE_DEPS
    engine_core
    engine_runtime
)

engine_add_test_executable(engine_unit_reflect_wire_key
    SOURCES
    reflect_wire_key_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_core
    engine_runtime
)

engine_add_test_executable(engine_unit_scripting
    SOURCES
    scripting_test.cpp
    PRIVATE_DEPS
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_script_property_scan
    SOURCES
    script_property_scan_test.cpp
    PRIVATE_DEPS
    engine_scripting
)

engine_add_test_executable(engine_unit_script_property_parity
    SOURCES
    script_property_parity_test.cpp
    PRIVATE_DEPS
    engine_scripting
    # Runs each script in a plain VM, the side of the parity it checks.
    engine_lua
    COMPILE_DEFINITIONS
    # The shipped scripts are the source tree's: the build's copy of the
    # sample project is the working directory other suites write their
    # own scripts into while this one runs.
    ENGINE_TEST_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)

engine_add_test_executable(engine_unit_lua_error_diagnostic
    SOURCES
    lua_error_diagnostic_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_core
)

engine_add_test_executable(engine_unit_lua_math_values
    SOURCES
    lua_math_values_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
    engine_math
    engine_core
)

engine_add_test_executable(engine_unit_lua_deterministic_math
    SOURCES
    lua_deterministic_math_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_math
    engine_core
)

engine_add_test_executable(engine_unit_collision_event_identity
    SOURCES
    collision_event_identity_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_primitive_collider
    SOURCES
    primitive_collider_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_spawn_shape_transaction
    SOURCES
    spawn_shape_transaction_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_script_sweep_skip
    SOURCES
    script_sweep_skip_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_script_joint_result
    SOURCES
    script_joint_result_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_script_physics_finite_args
    SOURCES
    script_physics_finite_args_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_script_raycast_skip
    SOURCES
    script_raycast_skip_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_script_light_bridge
    SOURCES
    script_light_bridge_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_script_acceleration
    SOURCES
    script_acceleration_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_script_audio_finite_args
    SOURCES
    script_audio_finite_args_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_save_data_bindings
    SOURCES
    save_data_bindings_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_json_navigation
    SOURCES
    json_navigation_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_json_object_members
    SOURCES
    json_object_members_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_json_read_tracker
    SOURCES
    json_read_tracker_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_json_scratch
    SOURCES
    json_scratch_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_json_string_copy
    SOURCES
    json_string_copy_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_json_writer_layout
    SOURCES
    json_writer_layout_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_script_mount_resolution
    SOURCES
    script_mount_resolution_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
    engine_core
)

engine_add_test_executable(engine_unit_input_config_lua
    SOURCES
    input_config_lua_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_input_ingress_lua
    SOURCES
    input_ingress_lua_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_scripting_allocator
    SOURCES
    scripting_allocator_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/scripting/src
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_runtime_binding
    SOURCES
    runtime_binding_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

# Links scripting without the runtime: the boundary's link evidence.
engine_add_test_executable(engine_unit_scripting_link
    SOURCES
    scripting_link_test.cpp
    PRIVATE_DEPS
    engine_scripting
)

engine_add_test_executable(engine_unit_log_channel
    SOURCES
    log_channel_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_script_bridge_handle
    SOURCES
    script_bridge_handle_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_game_binding_state
    SOURCES
    game_binding_state_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_scene_serializer
    SOURCES
    scene_serializer_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_render_layer_serialization
    SOURCES
    render_layer_serialization_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_scene_version_gate
    SOURCES
    scene_version_gate_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_scene_validation_report
    SOURCES
    scene_validation_report_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_core
)

engine_add_test_executable(engine_unit_scene_document_path
    SOURCES
    scene_document_path_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_core
)

engine_add_test_executable(engine_unit_entity_handle_epoch
    SOURCES
    entity_handle_epoch_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/scripting/src
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_hull_provenance
    SOURCES
    hull_provenance_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_runtime_world
    SOURCES
    runtime_world_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_world_capacity_diagnostics
    SOURCES
    world_capacity_diagnostics_test.cpp
    PRIVATE_DEPS
    engine_core
    engine_runtime
)

engine_add_test_executable(engine_unit_world_state_hash
    SOURCES
    world_state_hash_test.cpp
    PRIVATE_DEPS
    engine_core
    engine_runtime
)

engine_add_test_executable(engine_unit_editor_asset_request
    SOURCES
    editor_asset_request_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_editor_material_bridge
    SOURCES
    editor_material_bridge_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_world_name_lookup
    SOURCES
    world_name_lookup_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_world_tag_set
    SOURCES
    world_tag_set_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_world_script_properties
    SOURCES
    world_script_properties_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_world_script_behaviours
    SOURCES
    world_script_behaviours_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_vfs
    SOURCES
    vfs_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_atomic_file
    SOURCES
    atomic_file_test.cpp
    PRIVATE_DEPS
    engine_core
)

# Durable-replacement protocol (audit #338): reaches core's private
# protocol header so the injected-fault cases run on the same function
# the production commit path calls.
engine_add_test_executable(engine_unit_durable_replace
    SOURCES
    durable_replace_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/core/src
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_input_steps
    SOURCES
    input_steps_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_input_log
    SOURCES
    input_log_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_input
    SOURCES
    input_test.cpp
    PRIVATE_DEPS
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    engine_core
)

engine_add_test_executable(engine_unit_profiler
    SOURCES
    profiler_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_profiler_tracks
    SOURCES
    profiler_tracks_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_cpu_scope_tally
    SOURCES
    cpu_scope_tally_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/core/src
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_pool_allocator
    SOURCES
    pool_allocator_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_engine_stats
    SOURCES
    engine_stats_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_gpu_profiler
    SOURCES
    gpu_profiler_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_unit_gpu_profiler_ring
    SOURCES
    gpu_profiler_ring_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/gpu_profiler.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/core/include
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_gpu_profiler_passes
    SOURCES
    gpu_profiler_passes_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/gpu_profiler.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_gpu_pass_timeline
    SOURCES
    gpu_pass_timeline_test.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/gpu_pass_timeline.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_pass_resources
    SOURCES
    pass_resources_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_resources.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/view_textures.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    ${CMAKE_SOURCE_DIR}/core/include
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_command_history
    SOURCES
    command_history_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_command_history_token
    SOURCES
    command_history_token_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_duplicate_entity
    SOURCES
    editor_duplicate_entity_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_command_transaction
    SOURCES
    editor_command_transaction_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_fonts
    SOURCES
    editor_fonts_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)
set_tests_properties(engine_unit_editor_fonts PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_unit_editor_first_launch_layout
    SOURCES
    editor_first_launch_layout_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_thumbnail_cache
    SOURCES
    editor_thumbnail_cache_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_session
    SOURCES
    editor_session_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_file_read
    SOURCES
    file_read_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_hash_text
    SOURCES
    hash_text_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_editor_content_browser_state
    SOURCES
    editor_content_browser_state_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_startup_scene
    SOURCES
    editor_startup_scene_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_recent_scenes
    SOURCES
    editor_recent_scenes_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_project_hub
    SOURCES
    editor_project_hub_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_recent_list
    SOURCES
    editor_recent_list_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_recent_projects
    SOURCES
    editor_recent_projects_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_user_data
    SOURCES
    editor_user_data_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_autosave
    SOURCES
    editor_autosave_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_scene_document
    SOURCES
    editor_scene_document_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_scene_document_prompt
    SOURCES
    editor_scene_document_prompt_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_scene_document_play_mode
    SOURCES
    editor_scene_document_play_mode_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_residue
    SOURCES
    editor_residue_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_layout
    SOURCES
    editor_layout_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_console_capture
    SOURCES
    editor_console_capture_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_font_fallback
    SOURCES
    editor_font_fallback_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_inspector_edit
    SOURCES
    editor_inspector_edit_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_entity_tags
    SOURCES
    editor_entity_tags_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_script_properties
    SOURCES
    editor_script_properties_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_sim_control
    SOURCES
    sim_control_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_startup_hold
    SOURCES
    startup_hold_test.cpp
    ${CMAKE_SOURCE_DIR}/runtime/src/startup_hold.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_play_transitions
    SOURCES
    play_transitions_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_log_journal
    SOURCES
    log_journal_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_loopback_socket
    SOURCES
    loopback_socket_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_mcp_socket
    SOURCES
    mcp_socket_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_mcp_protocol
    SOURCES
    mcp_protocol_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_mcp_lines
    SOURCES
    mcp_lines_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_console_command_specs
    SOURCES
    console_command_specs_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    ${CMAKE_SOURCE_DIR}/scripting/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_console_commands
    SOURCES
    editor_console_commands_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_screenshot
    SOURCES
    editor_screenshot_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_play_recording
    SOURCES
    editor_play_recording_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_linear_color
    SOURCES
    editor_linear_color_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_reference_look
    SOURCES
    editor_reference_look_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_script_behaviour_rows
    SOURCES
    editor_script_behaviour_rows_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_panel_frame
    SOURCES
    editor_panel_frame_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_rendering_panel
    SOURCES
    editor_rendering_panel_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_preferences_panel
    SOURCES
    editor_preferences_panel_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_orientation_gizmo
    SOURCES
    editor_orientation_gizmo_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_transform_gizmo
    SOURCES
    editor_transform_gizmo_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_gizmo_step
    SOURCES
    editor_gizmo_step_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_inspector_text_entry
    SOURCES
    editor_inspector_text_entry_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_view_values
    SOURCES
    editor_view_values_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_quit_play
    SOURCES
    editor_quit_play_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_material_edit
    SOURCES
    editor_material_edit_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_material_document
    SOURCES
    editor_material_document_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_particle_document
    SOURCES
    editor_particle_document_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_post_profile_document
    SOURCES
    editor_post_profile_document_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_live_edit
    SOURCES
    editor_live_edit_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_multi_edit
    SOURCES
    editor_multi_edit_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_inspector_metadata
    SOURCES
    editor_inspector_metadata_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_reference_pickers
    SOURCES
    editor_reference_pickers_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_component_registry
    SOURCES
    editor_component_registry_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_import_settings
    SOURCES
    editor_import_settings_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_asset_place
    SOURCES
    editor_asset_place_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_nav_mesh_bake
    SOURCES
    editor_nav_mesh_bake_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_asset_index
    SOURCES
    editor_asset_index_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_asset_create
    SOURCES
    editor_asset_create_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_assets_panel
    SOURCES
    editor_assets_panel_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_project_settings
    SOURCES
    editor_project_settings_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_asset_labels
    SOURCES
    editor_asset_labels_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_asset_usages
    SOURCES
    editor_asset_usages_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_shader_system
    SOURCES
    shader_system_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shader_system.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_content
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_audio
    SOURCES
    audio_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/audio/src
    PRIVATE_DEPS
    engine_audio
)
# Device-dependent checks report SKIPPED: when no audio device initializes,
# so ctest shows the run as skipped rather than counting them as passes.
set_tests_properties(engine_unit_audio PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_unit_audio_sound_reload
    SOURCES
    audio_sound_reload_test.cpp
    PRIVATE_DEPS
    engine_audio
)
set_tests_properties(engine_unit_audio_sound_reload PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_unit_audio_voice
    SOURCES
    audio_voice_test.cpp
    PRIVATE_DEPS
    engine_audio
)

engine_add_test_executable(engine_unit_audio_formats
    SOURCES
    audio_formats_test.cpp
    PRIVATE_DEPS
    engine_audio
    engine_content
)
target_compile_definitions(engine_unit_audio_formats PRIVATE
    ENGINE_AUDIO_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/data/audio")

engine_add_test_executable(engine_unit_audio_import_settings
    SOURCES
    audio_import_settings_test.cpp
    PRIVATE_DEPS
    engine_audio
    engine_content
)

engine_add_test_executable(engine_unit_texture_loader
    SOURCES
    texture_loader_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_unit_texel_downsample
    SOURCES
    texel_downsample_test.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/texel_downsample.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    ${CMAKE_SOURCE_DIR}/core/include
    PRIVATE_DEPS
    engine_core
    engine_math
    LABELS
    unit
)

engine_add_test_executable(engine_unit_texture_loader_handles
    SOURCES
    texture_loader_handle_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/texture_loader.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    ${CMAKE_SOURCE_DIR}/core/include
    ${ENGINE_STB_INCLUDE_DIR}
    PRIVATE_DEPS
    engine_core
    engine_content
    engine_math
)

engine_add_test_executable(engine_unit_prefab
    SOURCES
    prefab_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_prefab_hierarchy
    SOURCES
    prefab_hierarchy_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_audio_source_component
    SOURCES
    audio_source_component_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_audio_source_runtime
    SOURCES
    audio_source_runtime_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_audio
    engine_content
)

engine_add_test_executable(engine_unit_particle_system
    SOURCES
    particle_system_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_particle_emitters
    SOURCES
    particle_emitters_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_content
)

engine_add_test_executable(engine_unit_cluster_dag
    SOURCES
    cluster_dag_test.cpp
    PRIVATE_DEPS
    engine_renderer
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_taa_jitter
    SOURCES
    taa_jitter_test.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/taa_jitter.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_math
)

engine_add_test_executable(engine_unit_post_profile
    SOURCES
    post_profile_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
)

engine_add_test_executable(engine_unit_camera_post_profiles
    SOURCES
    camera_post_profiles_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_content
)

engine_add_test_executable(engine_unit_spring_arm_view
    SOURCES
    spring_arm_view_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_world_views
    SOURCES
    world_views_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_camera_rest
    SOURCES
    camera_rest_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_post_volume
    SOURCES
    post_volume_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_scene_fog
    SOURCES
    scene_fog_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_decal
    SOURCES
    decal_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_mesh_scatter
    SOURCES
    mesh_scatter_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_material_slots_codec
    SOURCES
    material_slots_codec_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_component_registry
    SOURCES
    component_registry_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
)

# ---- P1-M1: Engine Production Baseline ----

engine_add_test_executable(engine_unit_cvar_console
    SOURCES
    cvar_console_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_console_registration
    SOURCES
    console_registration_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_debug_draw
    SOURCES
    debug_draw_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_ecs_stress
    SOURCES
    ecs_stress_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_determinism
    SOURCES
    determinism_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_physics
)

engine_add_test_executable(engine_unit_mem_tracker
    SOURCES
    mem_tracker_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_entity_pool
    SOURCES
    entity_pool_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_service_locator
    SOURCES
    service_locator_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_runtime_service_registry
    SOURCES
    runtime_service_registry_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

# ---- P1-M2-C: Input System ----

engine_add_test_executable(engine_unit_input_map
    SOURCES
    input_map_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/core/src
    PRIVATE_DEPS
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    engine_core
)

engine_add_test_executable(engine_unit_touch_input
    SOURCES
    touch_input_test.cpp
    PRIVATE_DEPS
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    engine_core
)

# ---- P1-M3: Physics Engine Hardening ----

engine_add_test_executable(engine_unit_collision_layer
    SOURCES
    collision_layer_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_character_move
    SOURCES
    character_move_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_nav_mesh
    SOURCES
    nav_mesh_test.cpp
    PRIVATE_DEPS
    engine_navigation
)

engine_add_test_executable(engine_unit_navigation_bake
    SOURCES
    navigation_bake_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_navigation
)

engine_add_test_executable(engine_unit_nav_mesh_surface
    SOURCES
    nav_mesh_surface_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_navigation
)

engine_add_test_executable(engine_unit_nav_mesh_surface_file
    SOURCES
    nav_mesh_surface_file_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_navigation
)

engine_add_test_executable(engine_unit_nav_agent
    SOURCES
    nav_agent_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_navigation
)

engine_add_test_executable(engine_unit_collision_layer_matrix
    SOURCES
    collision_layer_matrix_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_joints
    SOURCES
    joint_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_joint_constraints
    SOURCES
    joint_constraint_test.cpp
    PRIVATE_DEPS
    engine_core
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_inertia
    SOURCES
    inertia_test.cpp
    PRIVATE_DEPS
    engine_core
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_gravity_scale
    SOURCES
    gravity_scale_test.cpp
    PRIVATE_DEPS
    engine_core
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_body_type
    SOURCES
    body_type_test.cpp
    PRIVATE_DEPS
    engine_core
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_joint_rank_deficient
    SOURCES
    joint_rank_deficient_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/physics/src/joints
    PRIVATE_DEPS
    engine_core
    engine_math
    engine_physics
)

engine_add_test_executable(engine_unit_manifold
    SOURCES
    manifold_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_manifold_warmstart
    SOURCES
    manifold_warmstart_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_contact_relaxation
    SOURCES
    contact_relaxation_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_tri_mesh
    SOURCES
    tri_mesh_test.cpp
    PRIVATE_DEPS
    engine_physics
)

engine_add_test_executable(engine_unit_tri_mesh_collision
    SOURCES
    tri_mesh_collision_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_collider_mesh_resolution
    SOURCES
    collider_mesh_resolution_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
    engine_content
    engine_physics
)

engine_add_test_executable(engine_unit_material_reference_load
    SOURCES
    material_reference_load_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
)

engine_add_test_executable(engine_unit_physics_query
    SOURCES
    physics_query_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_ccd
    SOURCES
    ccd_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_ccd_relative_motion
    SOURCES
    ccd_relative_motion_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_ccd_response
    SOURCES
    ccd_response_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_ccd_wave2_residuals
    SOURCES
    ccd_wave2_residuals_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_contact_angular
    SOURCES
    contact_angular_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_gjk_axis_aligned
    SOURCES
    gjk_axis_aligned_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_blocked_body_warning
    SOURCES
    blocked_body_warning_test.cpp
    PRIVATE_DEPS
    engine_core
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_speculative_contacts
    SOURCES
    speculative_contacts_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

# ---- P1-M4-A: Asset Database Hardening ----

engine_add_test_executable(engine_unit_asset_hash
    SOURCES
    asset_hash_test.cpp
    PRIVATE_DEPS
    engine_content
)

# ---- P1-M4-B: Dependency Graph ----

engine_add_test_executable(engine_unit_dependency_graph
    SOURCES
    dependency_graph_test.cpp
    ${CMAKE_SOURCE_DIR}/tools/asset_packer/dependency_graph.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/tools/asset_packer
    PRIVATE_DEPS
    engine_core
)

if(WIN32)
    target_compile_definitions(engine_unit_dependency_graph PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

engine_add_test_executable(engine_unit_thumbnail_resample
    SOURCES
    thumbnail_resample_test.cpp
    ${CMAKE_SOURCE_DIR}/tools/asset_packer/thumbnail_resample.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/tools/asset_packer
)


# ---- P1-M4-C: Async Streaming ----

engine_add_test_executable(engine_unit_async_streaming
    SOURCES
    async_streaming_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_streaming_script_retire
    SOURCES
    streaming_script_retire_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_streamed_mesh_reload
    SOURCES
    streamed_mesh_reload_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
)

# ---- P1-M4-D: LRU Eviction ----

engine_add_test_executable(engine_unit_lru_cache
    SOURCES
    lru_cache_test.cpp
    PRIVATE_DEPS
    engine_content
)

engine_add_test_executable(engine_unit_import_settings
    SOURCES
    import_settings_test.cpp
    PRIVATE_DEPS
    engine_core
)

# ---- P1-M5: Deferred Rendering ----

engine_add_test_executable(engine_unit_light_collect_cast_shadow
    SOURCES
    light_collect_cast_shadow_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_forward_light_selection
    SOURCES
    forward_light_selection_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_flush_uniforms.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_lookup_params.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/forward_light_selection.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/material_texture_upload.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/mesh_draw.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/program_parameters.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/program_parameter_upload.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_skinning.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_math.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/render_settings.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

# The capture pass with the forward-draw helper it shares, against the
# fake device; the texture system and mesh registry are link seams.
engine_add_test_executable(engine_unit_scene_capture_flush
    SOURCES
    scene_capture_flush_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_flush_captures.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/offscreen_instance_sets.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/instance_set_shadows.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/instance_cull_record.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_target.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_flush_uniforms.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_lookup_params.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/forward_light_selection.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/material_texture_upload.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/mesh_draw.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/program_parameters.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/program_parameter_upload.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_skinning.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_capture.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_math.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/render_settings.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_resources.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/view_textures.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

# Compiles the resource TUs directly so the test's render_device() is the
# device they create through.
engine_add_test_executable(engine_unit_render_target_wrap
    SOURCES
    render_target_wrap_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_capture.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_post_resources.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_resources.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/view_textures.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

# The production shadow passes over a fake device, which the three suites
# below drive through one harness.
set(ENGINE_SHADOW_PASS_SOURCES
    shadow_flush_harness.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_flush_shadows.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/instance_set_shadows.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/instance_cull_record.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_target.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_caster_draw.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/mesh_draw.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_math.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/render_settings.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_map.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/cube_faces.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_resources.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/view_textures.cpp
)

engine_add_test_executable(engine_unit_shadow_caster_flush
    SOURCES
    shadow_caster_flush_test.cpp
    ${ENGINE_SHADOW_PASS_SOURCES}
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_shadow_caster_motion
    SOURCES
    shadow_caster_motion_test.cpp
    ${ENGINE_SHADOW_PASS_SOURCES}
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_local_shadow_cache
    SOURCES
    local_shadow_cache_test.cpp
    ${ENGINE_SHADOW_PASS_SOURCES}
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_deferred_light_component
    SOURCES
    deferred_light_component_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_light_culling
    SOURCES
    light_culling_test.cpp
    PRIVATE_DEPS
    engine_renderer
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_command_buffer
    SOURCES
    command_buffer_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_renderer
    engine_math
    engine_core
)

engine_add_test_executable(engine_unit_renderer_lifecycle
    SOURCES
    renderer_lifecycle_test.cpp
    PRIVATE_DEPS
    engine_renderer
    engine_math
    engine_core
)

engine_add_test_executable(engine_unit_screenshot_tga
    SOURCES
    screenshot_tga_test.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/screenshot_tga.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_screenshot_png
    SOURCES
    screenshot_png_test.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/screenshot_png.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${ENGINE_STB_INCLUDE_DIR}
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_command_buffer_post_chain
    SOURCES
    command_buffer_post_chain_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/auto_exposure_pass.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/bloom_pass.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_flush_post.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/tonemap_pass.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_target.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_post_resources.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_resources.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/view_textures.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/texture_loader.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/view_post.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    ${ENGINE_STB_INCLUDE_DIR}
    PRIVATE_DEPS
    engine_core
    engine_content
    engine_math
)

engine_add_test_executable(engine_unit_deferred_pass_viewport
    SOURCES
    deferred_pass_viewport_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_flush_deferred.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/forward_draws.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/mesh_draw.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/forward_over_pass.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/sky_pass.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_flush_uniforms.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_lookup_params.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/forward_light_selection.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/material_texture_upload.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/program_parameters.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/program_parameter_upload.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_math.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_sky.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_ibl.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/cube_faces.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_target.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/render_settings.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_map.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_resources.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/view_textures.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_command_buffer_reload_contract
    SOURCES
    command_buffer_reload_contract_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/renderer_lifetime.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_init_core.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_init_environment.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_init_lighting.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_programs.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_init_post.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/auto_exposure_pass_programs.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/bloom_pass_programs.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/debug_overlay_pass.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/debug_overlay_pass_programs.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/deferred_lighting_programs.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_lookup_params.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_math.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/forward_programs.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/fxaa_pass_programs.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/gbuffer_pass_programs.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/ssao_pass_programs.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/frame_pass.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/view_post.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_sky.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_ibl.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/cube_faces.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_target.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_post_resources.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_resources.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/view_textures.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shader_system.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_map.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/render_settings.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/render_settings_table.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/texture_loader.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    ${ENGINE_STB_INCLUDE_DIR}
    PRIVATE_DEPS
    engine_core
    engine_content
    engine_math
)

engine_add_test_executable(engine_unit_cube_faces
    SOURCES
    cube_faces_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/cube_faces.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_command_buffer_ibl_bake
    SOURCES
    command_buffer_ibl_bake_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_ibl.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/cube_faces.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_target.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/render_settings.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_reflection_probe_bake
    SOURCES
    reflection_probe_bake_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_reflection_probes.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_ibl.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/cube_faces.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_target.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/render_settings.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_pass_target
    SOURCES
    pass_target_test.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_target.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_pipeline_cache
    SOURCES
    pipeline_cache_test.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pipeline_cache.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_pipeline_key
    SOURCES
    pipeline_key_test.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pipeline_key.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_command_buffer_debug_overlay
    SOURCES
    command_buffer_debug_overlay_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/debug_overlay_pass.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/pass_target.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_math.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_mesh_section_draw
    SOURCES
    mesh_section_draw_test.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/mesh_draw.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_builder.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_command_buffer_alloc_safety
    SOURCES
    command_buffer_alloc_safety_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_flush_uniforms.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_lookup_params.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/forward_light_selection.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/material_texture_upload.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/mesh_draw.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/program_parameters.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/program_parameter_upload.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_skinning.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_math.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/render_settings.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_native_thread
    SOURCES
    native_thread_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_shader_reload
    SOURCES
    shader_reload_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shader_system.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_content
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_shader_load_report
    SOURCES
    shader_load_report_test.cpp
    ../fake_render_device.cpp
    PRIVATE_DEPS
    engine_renderer
    engine_content
    engine_core
)

# What every pass asks the shader system for, against the engine's own cook
# manifest; bgfx for the device context whose table the suite adjusts.
engine_add_test_executable(engine_unit_shader_requests
    SOURCES
    shader_requests_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_renderer
    engine_core
    bgfx
    COMPILE_DEFINITIONS
    ENGINE_TEST_SHADER_MANIFEST="${ENGINE_ENGINE_ASSET_SOURCE_DIR}/shaders/bgfx/shaders.manifest"
)

engine_add_test_executable(engine_unit_project_assets
    SOURCES
    project_assets_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    engine_core
)

engine_add_test_executable(engine_unit_asset_relocation
    SOURCES
    asset_relocation_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_content
    engine_core
)

# The whole library with the fake device in place of the real one, since
# the session's move reaches the shader system through the runtime.
engine_add_test_executable(engine_unit_surface_relocation
    SOURCES
    surface_relocation_test.cpp
    ../fake_render_device.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    engine_core
)

engine_add_test_executable(engine_unit_mesh_primitives
    SOURCES
    mesh_primitives_test.cpp
    PRIVATE_DEPS
    engine_renderer
    engine_math
    engine_core
)

# ---- P1-M5-C: Shadow Maps ----

engine_add_test_executable(engine_unit_shadow_map
    SOURCES
    shadow_map_test.cpp
    PRIVATE_DEPS
    engine_renderer
    engine_math
)

engine_add_test_executable(engine_unit_spot_shadow
    SOURCES
    spot_shadow_test.cpp
    PRIVATE_DEPS
    engine_renderer
    engine_math
)

engine_add_test_executable(engine_unit_point_shadow
    SOURCES
    point_shadow_test.cpp
    PRIVATE_DEPS
    engine_renderer
    engine_math
)

engine_add_test_executable(engine_unit_shadow_lookup_params
    SOURCES
    shadow_lookup_params_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_lookup_params.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_map.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/cube_faces.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_math.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
    COMPILE_DEFINITIONS
    # The text of the shader whose parameters the suite holds the C++ side to.
    ENGINE_TEST_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)

engine_add_test_executable(engine_unit_shadow_cascade_constants
    SOURCES
    shadow_cascade_constants_test.cpp
    PRIVATE_DEPS
    engine_renderer
    engine_math
)

# ---- P1-M6-A: Environment Reflection Probes ----

engine_add_test_executable(engine_unit_reflection_probe_component
    SOURCES
    reflection_probe_component_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

# ---- P1-M6 residual: Scene capture (render-to-texture) ----

engine_add_test_executable(engine_unit_scene_capture_component
    SOURCES
    scene_capture_component_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

# ---- P1-M6-C: Static/Foliage Instancing ----

engine_add_test_executable(engine_unit_foliage_patch_component
    SOURCES
    foliage_patch_component_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

# ---- P1-M7-A: Animation Skeleton Import ----

if(ENGINE_BUILD_TOOLS)
    engine_add_test_executable(engine_unit_skeleton_import
        SOURCES
        skeleton_import_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cgltf_impl.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/skeleton_import.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
        ${CMAKE_SOURCE_DIR}/math/include
        ${ENGINE_CGLTF_INCLUDE_DIR}
    )

    engine_add_test_executable(engine_unit_animation_import
        SOURCES
        animation_import_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/animation_import.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/gltf_bounds.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cgltf_impl.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
        ${CMAKE_SOURCE_DIR}/math/include
        ${ENGINE_CGLTF_INCLUDE_DIR}
    )

    engine_add_test_executable(engine_unit_anim_cook
        SOURCES
        anim_cook_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/anim_cook.cpp
        PRIVATE_DEPS
        engine_runtime
        engine_core
        engine_math
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
    )

    engine_add_test_executable(engine_unit_cook_stamp
        SOURCES
        cook_stamp_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cook_stamp.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/stale_outputs.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
        ${ENGINE_CGLTF_INCLUDE_DIR}
        PRIVATE_DEPS
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        _CRT_SECURE_NO_WARNINGS
    )

    engine_add_test_executable(engine_unit_cooked_documents
        SOURCES
        cooked_documents_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cooked_documents.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cook_stamp.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/stale_outputs.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
        ${ENGINE_CGLTF_INCLUDE_DIR}
        PRIVATE_DEPS
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        _CRT_SECURE_NO_WARNINGS
    )

    engine_add_test_executable(engine_unit_renamed_cook
        SOURCES
        renamed_cook_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cooked_documents.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cook_stamp.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/stale_outputs.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
        ${ENGINE_CGLTF_INCLUDE_DIR}
        PRIVATE_DEPS
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        _CRT_SECURE_NO_WARNINGS
    )

    engine_add_test_executable(engine_unit_generated_manifest
        SOURCES
        generated_manifest_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/generated_manifest.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
        PRIVATE_DEPS
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        _CRT_SECURE_NO_WARNINGS
    )

    engine_add_test_executable(engine_unit_thumbnail_paths
        SOURCES
        thumbnail_paths_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/stb_impl.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/thumbnail_generate.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/thumbnail_resample.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/mesh_cook.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/source_contents_record.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/gltf_bounds.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cook_stamp.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/dependency_graph.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cgltf_impl.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
        ${ENGINE_CGLTF_INCLUDE_DIR}
        ${ENGINE_STB_INCLUDE_DIR}
        PRIVATE_DEPS
        engine_content
        engine_core
        engine_math
        engine_physics
        COMPILE_DEFINITIONS
        _CRT_SECURE_NO_WARNINGS
    )

    engine_add_test_executable(engine_unit_anim_controller
        SOURCES
        anim_controller_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/anim_cook.cpp
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_core
        engine_math
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
    )

    engine_add_test_executable(engine_unit_anim_controller_capacity
        SOURCES
        anim_controller_capacity_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/anim_cook.cpp
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_core
        engine_math
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
    )

    engine_add_test_executable(engine_unit_skinned_mesh_cook
        SOURCES
        skinned_mesh_cook_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/mesh_cook.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/source_contents_record.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/gltf_bounds.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cook_stamp.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/dependency_graph.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cgltf_impl.cpp
        PRIVATE_DEPS
        engine_content
        engine_core
        engine_math
        engine_physics
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
        ${ENGINE_CGLTF_INCLUDE_DIR}
    )

    if(WIN32)
        target_compile_definitions(engine_unit_skinned_mesh_cook PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()

    engine_add_test_executable(engine_unit_mesh_streams_cook
        SOURCES
        mesh_streams_cook_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/mesh_cook.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/source_contents_record.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/gltf_bounds.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cook_stamp.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/dependency_graph.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cgltf_impl.cpp
        PRIVATE_DEPS
        engine_content
        engine_core
        engine_math
        engine_physics
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
        ${ENGINE_CGLTF_INCLUDE_DIR}
    )

    # The packer's cook stamp parser uses sscanf, which the Windows CRT
    # deprecates, as engine_unit_skinned_mesh_cook does.
    if(WIN32)
        target_compile_definitions(engine_unit_mesh_streams_cook PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()

    engine_add_test_executable(engine_unit_mesh_sections_cook
        SOURCES
        mesh_sections_cook_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/mesh_cook.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/source_contents_record.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/gltf_bounds.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cook_stamp.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/dependency_graph.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cgltf_impl.cpp
        PRIVATE_DEPS
        engine_content
        engine_core
        engine_math
        engine_physics
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
        ${ENGINE_CGLTF_INCLUDE_DIR}
    )
    # As for engine_unit_mesh_streams_cook: the cook stamp parser's sscanf.
    if(WIN32)
        target_compile_definitions(engine_unit_mesh_sections_cook PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()

    engine_add_test_executable(engine_unit_surface_parameters
        SOURCES
        surface_parameters_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/surface_parameters.cpp
        PRIVATE_DEPS
        engine_core
        # For kAuthoredSurfaceTextureUnits, which the reader counts against.
        engine_renderer
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
    )

    engine_add_test_executable(engine_unit_gltf_material_cook
        SOURCES
        gltf_material_cook_test.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/gltf_material_cook.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cooked_documents.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cook_stamp.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/stale_outputs.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/anim_cook.cpp
        ${CMAKE_SOURCE_DIR}/tools/asset_packer/cgltf_impl.cpp
        PRIVATE_DEPS
        engine_renderer
        engine_content
        engine_core
        engine_math
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/tools/asset_packer
        ${ENGINE_CGLTF_INCLUDE_DIR}
        COMPILE_DEFINITIONS
        _CRT_SECURE_NO_WARNINGS
    )
endif()

# ---- P1-M12-A: Platform Paths ----

engine_add_test_executable(engine_unit_platform_window
    SOURCES
    platform_window_test.cpp
    PRIVATE_DEPS
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    engine_core
)

engine_add_test_executable(engine_unit_platform_gpu_driver
    SOURCES
    platform_gpu_driver_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_platform_unattended
    SOURCES
    platform_unattended_test.cpp
    PRIVATE_DEPS
    # Sets and clears ENGINE_UNATTENDED through SDL's portable environment.
    ${ENGINE_SDL_TARGET}
    engine_core
)

engine_add_test_executable(engine_unit_platform_cursor
    SOURCES
    platform_cursor_test.cpp
    PRIVATE_DEPS
    # Builds native SDL focus events to drive the pump the way a window does.
    ${ENGINE_SDL_TARGET}
    engine_core
)

# Needs a desktop: the `window` label is what CI runs on Linux under its
# virtual X display; elsewhere the plain test step has one.
engine_add_test_executable(engine_unit_platform_cursor_window
    SOURCES
    platform_cursor_window_test.cpp
    PRIVATE_DEPS
    # Reads SDL's per-window cursor state to check what the platform set.
    ${ENGINE_SDL_TARGET}
    engine_core
    LABELS
    window
)
set_tests_properties(engine_unit_platform_cursor_window PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_unit_local_time
    SOURCES
    local_time_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_platform_window_frame
    SOURCES
    platform_window_frame_test.cpp
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_platform_window_frame_window
    SOURCES
    platform_window_frame_window_test.cpp
    PRIVATE_DEPS
    # Reads SDL's borderless flag to check what the platform set.
    ${ENGINE_SDL_TARGET}
    engine_core
    LABELS
    window
)
set_tests_properties(engine_unit_platform_window_frame_window PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_unit_platform_caps
    SOURCES
    platform_caps_test.cpp
    PRIVATE_DEPS
    engine_core
)

# Reaches core's private platform header for the file URL a folder is shown
# through off Windows, which every host then checks.
engine_add_test_executable(engine_unit_platform_paths
    SOURCES
    platform_paths_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/core/src
    PRIVATE_DEPS
    engine_core
)

engine_add_test_executable(engine_unit_app_content
    SOURCES
    app_content_test.cpp
    PRIVATE_DEPS
    engine_core
)

# ---- §0-3: Engine Pipeline Decomposition ----

engine_add_test_executable(engine_unit_engine_pipeline
    SOURCES
    engine_pipeline_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    engine_runtime
)

engine_add_test_executable(engine_unit_run_result
    SOURCES
    run_result_test.cpp
    PRIVATE_DEPS
    engine_runtime
)

engine_add_test_executable(engine_unit_material_asset
    SOURCES
    material_asset_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

# ---- Issue #160: texture-backed PBR materials ----

engine_add_test_executable(engine_unit_material_asset_v2
    SOURCES
    material_asset_v2_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_unit_material_reload
    SOURCES
    material_reload_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_unit_material_live_edges
    SOURCES
    material_live_edges_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_unit_material_program
    SOURCES
    material_program_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_unit_material_texture_uv
    SOURCES
    material_texture_uv_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_unit_texture_hot_reload
    SOURCES
    texture_hot_reload_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_unit_material_version_gate
    SOURCES
    material_version_gate_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_unit_material_texture_resolve
    SOURCES
    material_texture_resolve_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

engine_add_test_executable(engine_unit_material_writer
    SOURCES
    material_writer_test.cpp
    PRIVATE_DEPS
    engine_renderer
)

# ---- H-16 (#85): async-load handle reclamation ----

engine_add_test_executable(engine_unit_asset_load_recovery
    SOURCES
    asset_load_recovery_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_script_asset_path_resolution
    SOURCES
    script_asset_path_resolution_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
)

engine_add_test_executable(engine_unit_scene_path_length
    SOURCES
    scene_path_length_test.cpp
    PRIVATE_DEPS
    engine_runtime
)
# Links the real uniform uploads rather than stubbing them: the point is
# what the shared forward-draw helper writes, so a stub would assert
# nothing. The pass-level helpers it does not reach come from the same
# translation unit.
engine_add_test_executable(engine_unit_forward_draw_uniforms
    SOURCES
    forward_draw_uniforms_test.cpp
    ../fake_render_device.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_flush_uniforms.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/shadow_lookup_params.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/forward_light_selection.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/material_texture_upload.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/mesh_draw.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/program_parameters.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/program_parameter_upload.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_skinning.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_context.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/command_buffer_math.cpp
    ${CMAKE_SOURCE_DIR}/renderer/src/render_settings.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/include
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_core
    engine_math
)

engine_add_test_executable(engine_unit_platform_rider_ccd
    SOURCES
    platform_rider_ccd_test.cpp
    PRIVATE_DEPS
    engine_physics
    engine_runtime
)

engine_add_test_executable(engine_unit_editor_shortcuts
    SOURCES
    editor_shortcuts_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_frame_selection
    SOURCES
    editor_frame_selection_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_scene_query
    SOURCES
    editor_scene_query_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_view_drag
    SOURCES
    editor_view_drag_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    # Reads where SDL put the cursor back and queues a focus loss.
    ${ENGINE_SDL_TARGET}
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_light_gizmos
    SOURCES
    editor_light_gizmos_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_audio_gizmo
    SOURCES
    editor_audio_gizmo_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_audio_preview
    SOURCES
    editor_audio_preview_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    engine_audio
    engine_content
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_import_contents
    SOURCES
    editor_import_contents_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    engine_content
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_selection_commands
    SOURCES
    editor_selection_commands_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_action_commands
    SOURCES
    editor_action_commands_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_scene_view_commands
    SOURCES
    editor_scene_view_commands_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_agent_keyboard
    SOURCES
    agent_keyboard_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    # Reads the native events a control reads.
    ${ENGINE_SDL_TARGET}
    engine_runtime
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_agent_pointer
    SOURCES
    agent_pointer_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    # Names a key of its own to push beside the pointer's steps.
    ${ENGINE_SDL_TARGET}
    engine_runtime
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_agent_edits
    SOURCES
    editor_agent_edits_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_grid
    SOURCES
    editor_grid_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_symbols
    SOURCES
    editor_symbols_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_theme
    SOURCES
    editor_theme_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_hierarchy_walk
    SOURCES
    editor_hierarchy_walk_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_frame_history
    SOURCES
    editor_frame_history_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_profiler_panel
    SOURCES
    editor_profiler_panel_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_inspector_header
    SOURCES
    editor_inspector_header_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_add_component
    SOURCES
    editor_add_component_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_inspector_subject
    SOURCES
    editor_inspector_subject_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_typed_commands
    SOURCES
    editor_typed_commands_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_inspector_rows
    SOURCES
    editor_inspector_rows_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_panel_menus
    SOURCES
    editor_panel_menus_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_log_toolbar
    SOURCES
    editor_log_toolbar_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_facet_controls
    SOURCES
    editor_facet_controls_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_dialog
    SOURCES
    editor_dialog_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_menu_keys
    SOURCES
    editor_menu_keys_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_mesh_material
    SOURCES
    editor_mesh_material_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_chrome
    SOURCES
    editor_chrome_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_entity_menus
    SOURCES
    editor_entity_menus_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_panel_windows
    SOURCES
    editor_panel_windows_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_property_rows
    SOURCES
    editor_property_rows_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_asset_editors
    SOURCES
    editor_asset_editors_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_asset_menus
    SOURCES
    editor_asset_menus_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_asset_details
    SOURCES
    editor_asset_details_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_import_state
    SOURCES
    editor_import_state_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_layer_matrix
    SOURCES
    editor_layer_matrix_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_panel_widths
    SOURCES
    editor_panel_widths_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_scene_overlays
    SOURCES
    editor_scene_overlays_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_picker_lists
    SOURCES
    editor_picker_lists_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_item_lists
    SOURCES
    editor_item_lists_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_preference_store
    SOURCES
    editor_preference_store_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_entity_creations
    SOURCES
    editor_entity_creations_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_entities_panel
    SOURCES
    editor_entities_panel_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_delete_selection
    SOURCES
    editor_delete_selection_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_camera
    SOURCES
    editor_camera_test.cpp
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_component_clipboard
    SOURCES
    editor_component_clipboard_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_editor_entity_clipboard
    SOURCES
    editor_entity_clipboard_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

engine_add_test_executable(engine_unit_app_icon
    SOURCES
    app_icon_test.cpp
    ${CMAKE_SOURCE_DIR}/tools/app_icon/icon_files.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/tools/app_icon
    ${ENGINE_STB_INCLUDE_DIR}
    PRIVATE_DEPS
    engine_core
)

# The editor and the player run without a terminal on each desktop
# platform, under the engine's icon and a name a person reads: from each
# target's own build properties and the files it was built into.
if(TARGET engine_editor_app AND TARGET engine_player
   AND NOT (ENGINE_TARGET_PLATFORM STREQUAL "Web"))
    engine_add_test_executable(engine_unit_app_gui_target
        SOURCES
        app_gui_target_test.cpp
        PRIVATE_DEPS
        engine_core
        COMPILE_DEFINITIONS
        "ENGINE_APP_FILE=\"$<TARGET_FILE:engine_editor_app>\""
        "ENGINE_PLAYER_FILE=\"$<TARGET_FILE:engine_player>\""
        "ENGINE_APP_WIN32_EXECUTABLE=$<BOOL:$<TARGET_PROPERTY:engine_editor_app,WIN32_EXECUTABLE>>"
        "ENGINE_APP_MACOSX_BUNDLE=$<BOOL:$<TARGET_PROPERTY:engine_editor_app,MACOSX_BUNDLE>>"
        "ENGINE_APP_DESKTOP_FILE=\"$<TARGET_FILE_DIR:engine_editor_app>/engine_editor_app.desktop\""
        "ENGINE_PLAYER_WIN32_EXECUTABLE=$<BOOL:$<TARGET_PROPERTY:engine_player,WIN32_EXECUTABLE>>"
        "ENGINE_PLAYER_MACOSX_BUNDLE=$<BOOL:$<TARGET_PROPERTY:engine_player,MACOSX_BUNDLE>>"
        "ENGINE_PLAYER_DESKTOP_FILE=\"$<TARGET_FILE_DIR:engine_player>/engine_player.desktop\""
    )
    add_dependencies(engine_unit_app_gui_target engine_editor_app engine_player)
endif()

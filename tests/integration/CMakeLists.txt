# Verifies tests behavior for the Engine test suite.

engine_add_test_executable(engine_integration_ecs
    SOURCES
    smoke_integration.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_camera_prep
    SOURCES
    pipeline_camera_prep_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    gpu;integration
)

engine_add_test_executable(engine_integration_pipeline_render_views
    SOURCES
    pipeline_render_views_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)
set_tests_properties(engine_integration_pipeline_render_views PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_pipeline_camera_rest
    SOURCES
    pipeline_camera_rest_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_camera_cut
    SOURCES
    pipeline_camera_cut_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_view_continuity
    SOURCES
    pipeline_view_continuity_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)
set_tests_properties(engine_integration_pipeline_view_continuity PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_pipeline_paused_edit
    SOURCES
    pipeline_paused_edit_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

# Reads presented pixels back, so it draws on a real device.
engine_add_test_executable(engine_integration_deferred_tile_wrap_gpu
    SOURCES
    deferred_tile_wrap_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_deferred_tile_wrap_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")
# The default backend on Windows is Vulkan, whose texture limit on current
# hardware is above the 16384 of D3D11 and D3D12 that the 7680-wide case
# is about, so the same executable runs a second time where that limit is
# the real one.
if(WIN32)
    add_test(NAME engine_integration_deferred_tile_wrap_gpu_d3d11
        COMMAND engine_integration_deferred_tile_wrap_gpu)
    set_tests_properties(engine_integration_deferred_tile_wrap_gpu_d3d11
        PROPERTIES
        LABELS "gpu;integration"
        ENVIRONMENT "ENGINE_CVAR_r_bgfx_renderer=d3d11"
        SKIP_REGULAR_EXPRESSION "SKIPPED:")
    add_test(NAME engine_integration_deferred_tile_wrap_gpu_d3d12
        COMMAND engine_integration_deferred_tile_wrap_gpu)
    set_tests_properties(engine_integration_deferred_tile_wrap_gpu_d3d12
        PROPERTIES
        LABELS "gpu;integration"
        ENVIRONMENT "ENGINE_CVAR_r_bgfx_renderer=d3d12"
        SKIP_REGULAR_EXPRESSION "SKIPPED:")
endif()

engine_add_test_executable(engine_integration_instanced_batches_gpu
    SOURCES
    instanced_batches_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_instanced_batches_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_game_camera_gpu
    SOURCES
    game_camera_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_game_camera_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_skinned_forward_gpu
    SOURCES
    skinned_forward_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_skinned_forward_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_shadow_motion_gpu
    SOURCES
    shadow_motion_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_shadow_motion_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_mirrored_draw_gpu
    SOURCES
    mirrored_draw_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_mirrored_draw_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_between_steps_gpu
    SOURCES
    between_steps_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_between_steps_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_local_light_shadows_gpu
    SOURCES
    local_light_shadows_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_local_light_shadows_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_point_shadow_faces_gpu
    SOURCES
    point_shadow_faces_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_point_shadow_faces_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_shadow_start_gpu
    SOURCES
    shadow_start_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_shadow_start_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_offscreen_draws_gpu
    SOURCES
    offscreen_draws_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_offscreen_draws_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_forward_tail_capture_gpu
    SOURCES
    forward_tail_capture_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_forward_tail_capture_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_render_views_isolation_gpu
    SOURCES
    render_views_isolation_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_render_views_isolation_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# The renderer's worst frame against the device's pass budget, which the
# runtime's pipeline_warmup.h keeps the warm-up inside.
engine_add_test_executable(engine_integration_frame_pass_budget_gpu
    SOURCES
    frame_pass_budget_gpu_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_frame_pass_budget_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_gpu_pass_times_gpu
    SOURCES
    gpu_pass_times_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_gpu_pass_times_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_first_frame_shadows_gpu
    SOURCES
    first_frame_shadows_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_first_frame_shadows_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_post_edge_wrap_gpu
    SOURCES
    post_edge_wrap_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_post_edge_wrap_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# The compute, indirect-draw and device-state tests cook their own shaders
# (tests/gpu_shaders) with the production packer into this build tree, so
# the engine's content carries no test shader. Only a tree that cooks the
# engine's shaders has the packer and shaderc to do it.
if(TARGET bgfx_shader_cook)
    set(_engine_test_shader_dir "${CMAKE_CURRENT_BINARY_DIR}/cooked_test_shaders")
    add_custom_target(engine_test_shader_cook
        COMMAND $<TARGET_FILE:asset_packer>
            --shader-manifest "${CMAKE_SOURCE_DIR}/tests/gpu_shaders/shaders.manifest"
            --shader-out "${_engine_test_shader_dir}"
            --shaderc $<TARGET_FILE:shaderc>
            --shader-include "${bgfx_SOURCE_DIR}/bgfx/src"
            --profiles "${_ENGINE_SHADER_PROFILES}"
        COMMENT "Cooking the gpu tests' shaders"
    )
    add_dependencies(engine_test_shader_cook asset_packer shaderc)

    add_test(
        NAME engine_integration_asset_packer_surface
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSHADERC=$<TARGET_FILE:shaderc>"
            "-DBGFX_INCLUDE=${bgfx_SOURCE_DIR}/bgfx/src"
            "-DENGINE_SHADERS=${CMAKE_SOURCE_DIR}/engine_assets/shaders/bgfx"
            "-DSURFACE=${CMAKE_SOURCE_DIR}/tests/data/soft_toon.surface"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/surface_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_surface_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_surface
        PROPERTIES LABELS integration
    )

    # The GPU host draws materials naming the surfaces the driver cooks
    # into the sample project, before and after a recook; the driver
    # removes them again.
    engine_add_executable_target(authored_surface_gpu_host
        SOURCES
        authored_surface_gpu_test.cpp
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_content
    )

    add_test(
        NAME engine_integration_authored_surface_gpu
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSHADERC=$<TARGET_FILE:shaderc>"
            "-DBGFX_INCLUDE=${bgfx_SOURCE_DIR}/bgfx/src"
            "-DENGINE_SHADERS=${CMAKE_SOURCE_DIR}/engine_assets/shaders/bgfx"
            "-DHOST=$<TARGET_FILE:authored_surface_gpu_host>"
            "-DSURFACE=${CMAKE_SOURCE_DIR}/tests/data/soft_toon.surface"
            "-DSTAGING=${CMAKE_CURRENT_BINARY_DIR}/authored_surface_recook"
            "-DBUILD_ROOT=${CMAKE_BINARY_DIR}"
            "-DSOURCE_ROOT=${CMAKE_SOURCE_DIR}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/authored_surface_gpu_test.cmake
    )
    set_tests_properties(
        engine_integration_authored_surface_gpu
        PROPERTIES LABELS "gpu;integration"
        SKIP_REGULAR_EXPRESSION "SKIPPED:"
    )

    # The GPU host writes the images and materials naming the surface the
    # driver cooks into the sample project; the driver removes the surface.
    engine_add_executable_target(surface_texture_gpu_host
        SOURCES
        surface_texture_gpu_test.cpp
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_content
    )

    add_test(
        NAME engine_integration_surface_texture_gpu
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSHADERC=$<TARGET_FILE:shaderc>"
            "-DBGFX_INCLUDE=${bgfx_SOURCE_DIR}/bgfx/src"
            "-DENGINE_SHADERS=${CMAKE_SOURCE_DIR}/engine_assets/shaders/bgfx"
            "-DHOST=$<TARGET_FILE:surface_texture_gpu_host>"
            "-DSURFACE=${CMAKE_SOURCE_DIR}/tests/data/ramp_toon.surface"
            "-DBUILD_ROOT=${CMAKE_BINARY_DIR}"
            "-DSOURCE_ROOT=${CMAKE_SOURCE_DIR}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/surface_texture_gpu_test.cmake
    )
    set_tests_properties(
        engine_integration_surface_texture_gpu
        PROPERTIES LABELS "gpu;integration"
        SKIP_REGULAR_EXPRESSION "SKIPPED:"
    )

    # The GPU host cooks, renames and moves the surface the driver writes
    # into the sample project through the editor, and reads what a material
    # naming it draws after each; the driver removes it all again.
    engine_add_executable_target(editor_surface_gpu_host
        SOURCES
        editor_surface_gpu_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/src
        PRIVATE_DEPS
        engine_editor
        engine_runtime
        engine_renderer
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
    )
    add_dependencies(editor_surface_gpu_host asset_packer shaderc)

    add_test(
        NAME engine_integration_editor_surface_gpu
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DHOST=$<TARGET_FILE:editor_surface_gpu_host>"
            "-DSURFACE=${CMAKE_SOURCE_DIR}/tests/data/soft_toon.surface"
            "-DBUILD_ROOT=${CMAKE_BINARY_DIR}"
            "-DSOURCE_ROOT=${CMAKE_SOURCE_DIR}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/editor_surface_gpu_test.cmake
    )
    set_tests_properties(
        engine_integration_editor_surface_gpu
        PROPERTIES LABELS "gpu;integration"
        SKIP_REGULAR_EXPRESSION "SKIPPED:"
    )

    engine_add_test_executable(engine_integration_compute_dispatch_gpu
        SOURCES
        compute_dispatch_gpu_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/renderer/src
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_content
        LABELS
        gpu;integration
    )
    target_compile_definitions(engine_integration_compute_dispatch_gpu PRIVATE
        ENGINE_TEST_COMPUTE_SHADER_DIR="${_engine_test_shader_dir}")
    add_dependencies(engine_integration_compute_dispatch_gpu
        engine_test_shader_cook)
    set_tests_properties(engine_integration_compute_dispatch_gpu PROPERTIES
        SKIP_REGULAR_EXPRESSION "SKIPPED:")

    # Indirect draws whose arguments a dispatch wrote, drawn with the
    # tests' own compute and solid-colour probes.
    engine_add_test_executable(engine_integration_draw_indirect_gpu
        SOURCES
        draw_indirect_gpu_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/renderer/src
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_content
        LABELS
        gpu;integration
    )
    target_compile_definitions(engine_integration_draw_indirect_gpu PRIVATE
        ENGINE_TEST_SHADER_DIR="${_engine_test_shader_dir}")
    add_dependencies(engine_integration_draw_indirect_gpu
        engine_test_shader_cook)
    set_tests_properties(engine_integration_draw_indirect_gpu PROPERTIES
        SKIP_REGULAR_EXPRESSION "SKIPPED:")

    # A list appended with an atomic counter in a GpuWords buffer, drawn
    # by a vertex stage that reads it, with the tests' own probes.
    engine_add_test_executable(engine_integration_storage_words_gpu
        SOURCES
        storage_words_gpu_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/renderer/src
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_content
        LABELS
        gpu;integration
    )
    target_compile_definitions(engine_integration_storage_words_gpu PRIVATE
        ENGINE_TEST_SHADER_DIR="${_engine_test_shader_dir}")
    add_dependencies(engine_integration_storage_words_gpu
        engine_test_shader_cook)
    set_tests_properties(engine_integration_storage_words_gpu PROPERTIES
        SKIP_REGULAR_EXPRESSION "SKIPPED:")

    # Small triangles rasterized by a dispatch with 32-bit atomics, against
    # the same arithmetic on the CPU and the hardware's own rasterizer.
    engine_add_test_executable(engine_integration_small_triangles_gpu
        SOURCES
        small_triangles_gpu_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/renderer/src
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_content
        LABELS
        gpu;integration
    )
    target_compile_definitions(engine_integration_small_triangles_gpu PRIVATE
        ENGINE_TEST_SHADER_DIR="${_engine_test_shader_dir}")
    add_dependencies(engine_integration_small_triangles_gpu
        engine_test_shader_cook)
    set_tests_properties(engine_integration_small_triangles_gpu PROPERTIES
        SKIP_REGULAR_EXPRESSION "SKIPPED:")

    # A dispatch culling a GPU instance set into one draw per instance,
    # drawn with the set as the instance stream.
    engine_add_test_executable(engine_integration_instances_indirect_gpu
        SOURCES
        instances_indirect_gpu_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/renderer/src
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_content
        LABELS
        gpu;integration
    )
    target_compile_definitions(engine_integration_instances_indirect_gpu PRIVATE
        ENGINE_TEST_SHADER_DIR="${_engine_test_shader_dir}")
    add_dependencies(engine_integration_instances_indirect_gpu
        engine_test_shader_cook)
    set_tests_properties(engine_integration_instances_indirect_gpu PROPERTIES
        SKIP_REGULAR_EXPRESSION "SKIPPED:")

    # The engine's culling dispatch over 100,000 instances, against the
    # CPU's choice of them.
    engine_add_test_executable(engine_integration_instance_cull_gpu
        SOURCES
        instance_cull_gpu_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/renderer/src
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_content
        LABELS
        gpu;integration
    )
    target_compile_definitions(engine_integration_instance_cull_gpu PRIVATE
        ENGINE_TEST_SHADER_DIR="${_engine_test_shader_dir}")
    add_dependencies(engine_integration_instance_cull_gpu
        engine_test_shader_cook)
    set_tests_properties(engine_integration_instance_cull_gpu PROPERTIES
        SKIP_REGULAR_EXPRESSION "SKIPPED:")

    # The engine's depth pyramid and occluding cull: cubes behind a wall
    # dropped, every cube the wall leaves in view kept.
    engine_add_test_executable(engine_integration_instance_occlusion_gpu
        SOURCES
        instance_occlusion_gpu_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/renderer/src
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_content
        LABELS
        gpu;integration
    )
    target_compile_definitions(engine_integration_instance_occlusion_gpu
        PRIVATE ENGINE_TEST_SHADER_DIR="${_engine_test_shader_dir}")
    add_dependencies(engine_integration_instance_occlusion_gpu
        engine_test_shader_cook)
    set_tests_properties(engine_integration_instance_occlusion_gpu PROPERTIES
        SKIP_REGULAR_EXPRESSION "SKIPPED:")

    # Blend, scissor, cull and stencil state drawn with the tests' own
    # solid-colour probe and read back from the back buffer.
    engine_add_test_executable(engine_integration_device_state_gpu
        SOURCES
        device_state_gpu_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/renderer/src
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_content
        LABELS
        gpu;integration
    )
    target_compile_definitions(engine_integration_device_state_gpu PRIVATE
        ENGINE_TEST_SHADER_DIR="${_engine_test_shader_dir}")
    add_dependencies(engine_integration_device_state_gpu
        engine_test_shader_cook)
    set_tests_properties(engine_integration_device_state_gpu PROPERTIES
        SKIP_REGULAR_EXPRESSION "SKIPPED:")
endif()

engine_add_test_executable(engine_integration_brdf_lut_values_gpu
    SOURCES
    brdf_lut_values_gpu_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_brdf_lut_values_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_shader_program_budget_gpu
    SOURCES
    shader_program_budget_gpu_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_shader_program_budget_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_brdf_lut_edge_gpu
    SOURCES
    brdf_lut_edge_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_brdf_lut_edge_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_texture_mip_chain_gpu
    SOURCES
    texture_mip_chain_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_texture_mip_chain_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_shadow_cache_far_cascade_gpu
    SOURCES
    shadow_cache_far_cascade_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_shadow_cache_far_cascade_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")
# The same suite with the cascades' first render on other early frames
# (the suite's file comment lists them).
foreach(_first_render IN ITEMS after-boot-unchanged
        third-frame settled after-vsync-on after-vsync-off)
    string(REPLACE "-" "_" _first_render_suffix "${_first_render}")
    set(_far_cascade_test
        engine_integration_shadow_cache_far_cascade_gpu_${_first_render_suffix})
    add_test(NAME ${_far_cascade_test}
        COMMAND engine_integration_shadow_cache_far_cascade_gpu ${_first_render})
    set_tests_properties(${_far_cascade_test} PROPERTIES
        LABELS "gpu;integration"
        SKIP_REGULAR_EXPRESSION "SKIPPED:")
endforeach()
# The cvars the suite turns off after the fixture's first frame, given as
# boot values so that frame is not also the one the post stack changes on.
set_property(TEST
    engine_integration_shadow_cache_far_cascade_gpu_after_boot_unchanged
    PROPERTY ENVIRONMENT
    "ENGINE_CVAR_r_fog_mode=off;ENGINE_CVAR_r_bloom=0;ENGINE_CVAR_r_ssao=0;ENGINE_CVAR_r_fxaa=0")

# Resizes a settled window and checks every frame around it presents the
# whole picture, on whichever backend the lane runs.
engine_add_test_executable(engine_integration_window_resize_present_gpu
    SOURCES
    window_resize_present_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_window_resize_present_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# The editor's UI through its own SDL and bgfx ImGui backends across a
# window resize (#1311).
engine_add_test_executable(engine_integration_editor_ui_resize_gpu
    SOURCES
    editor_ui_resize_gpu_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    engine_editor
    engine_imgui
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_editor_ui_resize_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_srgb_texture_gpu
    SOURCES
    srgb_texture_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_srgb_texture_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_shape_textures_gpu
    SOURCES
    shape_textures_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_shape_textures_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_deferred_directional_lights_gpu
    SOURCES
    deferred_directional_lights_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_deferred_directional_lights_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_light_culling_mask_gpu
    SOURCES
    light_culling_mask_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_light_culling_mask_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_receive_shadows_gpu
    SOURCES
    receive_shadows_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_receive_shadows_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_mesh_scatter_gpu
    SOURCES
    mesh_scatter_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_mesh_scatter_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# The engine's frames culling a scatter against the frame before's depth
# pyramid, unchanged from frames that do not.
engine_add_test_executable(engine_integration_instance_occlusion_scene_gpu
    SOURCES
    instance_occlusion_scene_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_instance_occlusion_scene_gpu
    PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_decal_gpu
    SOURCES
    decal_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_decal_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_light_mask_shadows_gpu
    SOURCES
    light_mask_shadows_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_light_mask_shadows_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_deferred_emissive_hdr_gpu
    SOURCES
    deferred_emissive_hdr_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_deferred_emissive_hdr_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_post_nonfinite_gpu
    SOURCES
    post_nonfinite_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    engine_core
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_post_nonfinite_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_bloom_extent_gpu
    SOURCES
    bloom_extent_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    engine_core
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_bloom_extent_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_taa_gpu
    SOURCES
    taa_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
# The runs write, read and remove the same materials and capture under
# the sample's asset root, so ctest never runs them at once.
set_tests_properties(engine_integration_taa_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:"
    RESOURCE_LOCK taa_gpu_assets)
# The same checks on the deferred path, reprojecting by the G-buffer's depth.
add_test(NAME engine_integration_taa_deferred_gpu
    COMMAND engine_integration_taa_gpu deferred)
set_tests_properties(engine_integration_taa_deferred_gpu PROPERTIES
    LABELS "gpu;integration"
    SKIP_REGULAR_EXPRESSION "SKIPPED:"
    RESOURCE_LOCK taa_gpu_assets)
# The same checks forward with the square alpha-masked: the velocity pass
# must draw its cut-outs.
add_test(NAME engine_integration_taa_masked_gpu
    COMMAND engine_integration_taa_gpu masked)
set_tests_properties(engine_integration_taa_masked_gpu PROPERTIES
    LABELS "gpu;integration"
    SKIP_REGULAR_EXPRESSION "SKIPPED:"
    RESOURCE_LOCK taa_gpu_assets)
# The same checks forward with the square a foliage instance swaying in the
# wind: the velocity pass must replay the sway.
add_test(NAME engine_integration_taa_foliage_gpu
    COMMAND engine_integration_taa_gpu foliage)
set_tests_properties(engine_integration_taa_foliage_gpu PROPERTIES
    LABELS "gpu;integration"
    SKIP_REGULAR_EXPRESSION "SKIPPED:"
    RESOURCE_LOCK taa_gpu_assets)

engine_add_test_executable(engine_integration_motion_blur_gpu
    SOURCES
    motion_blur_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_motion_blur_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_dof_gpu
    SOURCES
    dof_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_dof_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_post_profile_gpu
    SOURCES
    post_profile_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_post_profile_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_post_look_mix_gpu
    SOURCES
    post_look_mix_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_post_look_mix_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_post_volume_gpu
    SOURCES
    post_volume_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_post_volume_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_particles_gpu
    SOURCES
    particles_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_particles_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_shading_models_gpu
    SOURCES
    shading_models_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_shading_models_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_scene_fog_gpu
    SOURCES
    scene_fog_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_scene_fog_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# Golden-image frames (#820). The references live in the source tree and
# a failed comparison writes its frame and difference image under the
# build tree, where CI uploads them.
engine_add_test_executable(engine_integration_golden_frames_gpu
    SOURCES
    golden_frames_gpu_test.cpp
    ../golden_image.cpp
    PRIVATE_INCLUDE_DIRS
    ${ENGINE_STB_INCLUDE_DIR}
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
target_compile_definitions(engine_integration_golden_frames_gpu PRIVATE
    ENGINE_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/golden/lavapipe"
    ENGINE_GOLDEN_OUT="${CMAKE_BINARY_DIR}/golden_out")
set_tests_properties(engine_integration_golden_frames_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_alpha_blend_gpu
    SOURCES
    alpha_blend_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_alpha_blend_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_overlay_layer_gpu
    SOURCES
    overlay_layer_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_overlay_layer_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_alpha_mask_shadow_gpu
    SOURCES
    alpha_mask_shadow_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_alpha_mask_shadow_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_vertex_colour_gpu
    SOURCES
    vertex_colour_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_vertex_colour_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_texture_uv_set_gpu
    SOURCES
    texture_uv_set_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_texture_uv_set_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_ssao_contact_gpu
    SOURCES
    ssao_contact_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_ssao_contact_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_auto_exposure_gpu
    SOURCES
    auto_exposure_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_auto_exposure_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# #1444: the device calls each draw costs stay inside the recorded budget.
engine_add_test_executable(engine_integration_device_call_budget_gpu
    SOURCES
    device_call_budget_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_device_call_budget_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# #1468: a frame draws with as many pipeline keys as it has distinct
# programs, states and targets, however much it draws.
engine_add_test_executable(engine_integration_frame_pipelines_gpu
    SOURCES
    frame_pipelines_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_frame_pipelines_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# #1563: a run is handed the pipelines the run before it compiled.
engine_add_test_executable(engine_integration_pipeline_cache_gpu
    SOURCES
    pipeline_cache_gpu_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/renderer/src
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_pipeline_cache_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# #1563: nothing in a scene is the first of its kind to be drawn when the
# camera turns to it.
engine_add_test_executable(engine_integration_pipeline_warmup_gpu
    SOURCES
    pipeline_warmup_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_pipeline_warmup_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# A player's first scene stays behind a black window until it can show whole
# (startup_hold.h), watched one presented frame at a time.
engine_add_test_executable(engine_integration_player_first_frame_gpu
    SOURCES
    player_first_frame_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_audio
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_player_first_frame_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# #1455: FXAA runs on every frame temporal AA did not resolve.
engine_add_test_executable(engine_integration_fxaa_gpu
    SOURCES
    fxaa_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_fxaa_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# #1441: the debug overlay, a row with state of its own, reaches the image.
engine_add_test_executable(engine_integration_debug_overlay_gpu
    SOURCES
    debug_overlay_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_debug_overlay_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# #1441: the tonemap stays required as a row of the frame pass set.
engine_add_test_executable(engine_integration_tonemap_required_gpu
    SOURCES
    tonemap_required_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_tonemap_required_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_scene_environment_gpu
    SOURCES
    scene_environment_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_scene_environment_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_deferred_sky_gpu
    SOURCES
    deferred_sky_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_deferred_sky_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_screenshot_region_gpu
    SOURCES
    screenshot_region_gpu_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${ENGINE_STB_INCLUDE_DIR}
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_screenshot_region_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_reflection_probe_gpu
    SOURCES
    reflection_probe_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_reflection_probe_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_environment_faces_gpu
    SOURCES
    environment_faces_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_environment_faces_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_environment_sun_gpu
    SOURCES
    environment_sun_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_environment_sun_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

# Drives the editor's ImGui bgfx renderer directly (editor/src is private),
# so it links engine_editor normally: only the renderer's objects are
# pulled in, and no editor bridge registers itself over the fixture's.
engine_add_test_executable(engine_integration_imgui_late_glyph_gpu
    SOURCES
    imgui_late_glyph_gpu_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    engine_editor
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_imgui_late_glyph_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_editor_cjk_glyph_gpu
    SOURCES
    editor_cjk_glyph_gpu_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    engine_editor
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_editor_cjk_glyph_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_editor_particle_panel_gpu
    SOURCES
    editor_particle_panel_gpu_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    engine_editor
    LABELS
    gpu;integration
)
set_tests_properties(engine_integration_editor_particle_panel_gpu PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_pipeline_tick_cadence
    SOURCES
    pipeline_tick_cadence_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_texture_system_bootstrap
    SOURCES
    texture_system_bootstrap_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    LABELS
    gpu;integration
)

engine_add_test_executable(engine_integration_texture_owner_shutdown_order
    SOURCES
    texture_owner_shutdown_order_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_teardown_run_state
    SOURCES
    pipeline_teardown_run_state_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    gpu;integration
)

engine_add_test_executable(engine_integration_engine_bootstrap_rollback
    SOURCES
    engine_bootstrap_rollback_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_audio
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_clock_reset
    SOURCES
    pipeline_clock_reset_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_acceptance_sequence
    SOURCES
    acceptance_sequence_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_coin_run_acceptance
    SOURCES
    coin_run_acceptance_test.cpp
    PRIVATE_DEPS
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    engine_runtime
    engine_scripting
    LABELS
    integration
)
# The same route played again in a real window with a render device: it
# must end on the headless play's state hash, so drawing cannot change what
# the simulation computes. CI runs it on lavapipe.
#
# It runs alone. Its route is key events delivered to a real window, and
# gpu suites share one display: another suite's window opening mid-route
# takes keyboard focus, the engine rightly releases the held key, and the
# player stops short of a coin.
add_test(NAME engine_integration_coin_run_acceptance_gpu
    COMMAND engine_integration_coin_run_acceptance --windowed)
set_tests_properties(engine_integration_coin_run_acceptance_gpu
    PROPERTIES LABELS "gpu;integration" RUN_SERIAL TRUE)

engine_add_test_executable(engine_integration_scene_mesh_resolution
    SOURCES
    scene_mesh_resolution_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_scene_material_resolution
    SOURCES
    scene_material_resolution_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_player_mode
    SOURCES
    player_mode_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_entity_tags
    SOURCES
    lua_entity_tags_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_script_properties
    SOURCES
    lua_script_properties_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_trigger_events
    SOURCES
    lua_trigger_events_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_character_controller
    SOURCES
    lua_character_controller_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_navigation
    SOURCES
    lua_navigation_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_navigation
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_nav_agent
    SOURCES
    lua_nav_agent_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_navigation
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_collision_layers
    SOURCES
    lua_collision_layers_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_render_layers
    SOURCES
    lua_render_layers_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_startup_template
    SOURCES
    startup_template_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_playground_sample
    SOURCES
    playground_sample_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_bootstrap_without_project
    SOURCES
    bootstrap_without_project_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_new_project
    SOURCES
    new_project_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_engine_mount
    SOURCES
    engine_mount_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_quiet_frames
    SOURCES
    quiet_frames_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_lifetime
    SOURCES
    pipeline_lifetime_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

# Helper plus driver: the contract is about what survives a process that
# exits without flushing, which cannot be observed from inside that
# process.
# NDEBUG on purpose: the contract under test is that the check survives
# the configuration that ships, which is the one <cassert> removed it from.
engine_add_executable_target(assertion_helper
    SOURCES
    assertion_helper.cpp
    PRIVATE_DEPS
    engine_core
    COMPILE_DEFINITIONS
    NDEBUG
)

add_test(
    NAME engine_integration_assertion_release
    COMMAND ${CMAKE_COMMAND}
        "-DHELPER=$<TARGET_FILE:assertion_helper>"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/assertion_release_test.cmake
)
set_tests_properties(
    engine_integration_assertion_release
    PROPERTIES LABELS integration
)

engine_add_executable_target(thread_affinity_helper
    SOURCES
    thread_affinity_helper.cpp
    PRIVATE_DEPS
    engine_renderer
)

add_test(
    NAME engine_integration_thread_affinity
    COMMAND ${CMAKE_COMMAND}
        "-DHELPER=$<TARGET_FILE:thread_affinity_helper>"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/thread_affinity_test.cmake
)
set_tests_properties(
    engine_integration_thread_affinity
    PROPERTIES
        LABELS integration
        SKIP_REGULAR_EXPRESSION "SKIPPED:"
)

engine_add_executable_target(crash_report_helper
    SOURCES
    crash_report_helper.cpp
    PRIVATE_DEPS
    engine_runtime
)

add_test(
    NAME engine_integration_crash_report
    COMMAND ${CMAKE_COMMAND}
        "-DHELPER=$<TARGET_FILE:crash_report_helper>"
        "-DASSET_ROOT=${CMAKE_SOURCE_DIR}/samples/island"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/crash_report_test.cmake
)
# The helper boots a default config from the sample project, so the
# engine's content is found through ENGINE_ROOT.
set_tests_properties(
    engine_integration_crash_report
    PROPERTIES LABELS integration
    ENVIRONMENT "ENGINE_ROOT=${CMAKE_SOURCE_DIR}/engine_assets"
)

engine_add_executable_target(log_flush_helper
    SOURCES
    log_flush_helper.cpp
    PRIVATE_DEPS
    engine_core
)

add_test(
    NAME engine_integration_log_flush_on_error
    COMMAND ${CMAKE_COMMAND}
        "-DHELPER=$<TARGET_FILE:log_flush_helper>"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/log_flush_on_error_test.cmake
)
set_tests_properties(
    engine_integration_log_flush_on_error
    PROPERTIES LABELS integration
)

engine_add_test_executable(engine_integration_input_tap_edge
    SOURCES
    input_tap_edge_test.cpp
    PRIVATE_DEPS
    engine_runtime
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    LABELS
    integration
)

engine_add_test_executable(engine_integration_cursor_mode
    SOURCES
    cursor_mode_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    ${ENGINE_SDL_TARGET}
    LABELS
    integration
)

engine_add_test_executable(engine_integration_release_edge
    SOURCES
    release_edge_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    ${ENGINE_SDL_TARGET}
    LABELS
    integration
)

engine_add_test_executable(engine_integration_fixed_tick_input
    SOURCES
    fixed_tick_input_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    LABELS
    integration
)

engine_add_test_executable(engine_integration_fixed_tick_physics_order
    SOURCES
    fixed_tick_physics_order_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_input_replay
    SOURCES
    input_replay_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    LABELS
    integration
)

engine_add_test_executable(engine_integration_play_recording
    SOURCES
    play_recording_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    LABELS
    integration
)

engine_add_test_executable(engine_integration_focus_loss_input
    SOURCES
    focus_loss_input_test.cpp
    PRIVATE_DEPS
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_stage_profile
    SOURCES
    pipeline_stage_profile_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_cpu_times
    SOURCES
    pipeline_cpu_times_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_play_session_audio
    SOURCES
    play_session_audio_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_audio
    LABELS
    integration
)

engine_add_test_executable(engine_integration_play_transition_queue
    SOURCES
    play_transition_queue_test.cpp
    PRIVATE_DEPS
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_session_end_with_run
    SOURCES
    session_end_with_run_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    engine_runtime
    engine_scripting
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
    LABELS
    integration
)

engine_add_test_executable(engine_integration_quit_end_play
    SOURCES
    quit_end_play_test.cpp
    PRIVATE_DEPS
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_ortho_camera_render
    SOURCES
    ortho_camera_render_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_renderer
    LABELS
    gpu;integration
)

engine_add_test_executable(engine_integration_vertical_slice
    SOURCES
    vertical_slice_integration.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_scheduler_stress
    SOURCES
    scheduler_stress.cpp
    PRIVATE_DEPS
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_thread_count_determinism
    SOURCES
    thread_count_determinism.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_determinism
    SOURCES
    determinism_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_script_moved_bodies
    SOURCES
    script_moved_bodies_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_tri_mesh_pipeline
    SOURCES
    tri_mesh_pipeline_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_ecs_stress_50k
    SOURCES
    ecs_stress_50k.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lifecycle
    SOURCES
    lifecycle_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_scene_flow
    SOURCES
    scene_flow_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_renderer
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_script_reload_generation
    SOURCES
    script_reload_generation_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_renderer
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_end_play_session_state
    SOURCES
    end_play_sees_session_state_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_play_matches_reload
    SOURCES
    play_matches_reload_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_fatal_recovery
    SOURCES
    fatal_recovery_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    engine_runtime
    engine_scripting
    LABELS
    integration
)

add_test(
    NAME engine_integration_fatal_device_recovery
    COMMAND ${CMAKE_COMMAND}
        "-DHELPER=$<TARGET_FILE:engine_integration_fatal_recovery>"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/run_fatal_device_recovery.cmake
)
set_tests_properties(
    engine_integration_fatal_device_recovery
    PROPERTIES LABELS integration
)

engine_add_test_executable(engine_integration_scene_load_collision_dispatch
    SOURCES
    scene_load_collision_dispatch_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_editor
    engine_runtime
    engine_scripting
    engine_renderer
    engine_physics
    engine_core
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
    LABELS
    integration
)

engine_add_test_executable(engine_integration_island_template
    SOURCES
    island_template_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_scene_footing
    SOURCES
    scene_footing_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_lifecycle
    SOURCES
    lua_lifecycle_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_script_begin_play_retry
    SOURCES
    script_begin_play_retry_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_script_behaviours
    SOURCES
    script_behaviours_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_script_namespaces
    SOURCES
    lua_script_namespaces_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_script_begin_play_spawn
    SOURCES
    script_begin_play_spawn_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_script_vm_alias_shutdown
    SOURCES
    script_vm_alias_shutdown_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_script_deferred_write
    SOURCES
    script_deferred_write_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_hotreload_rollback
    SOURCES
    hotreload_rollback_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_hotreload_scene_op_rollback
    SOURCES
    hotreload_scene_op_rollback_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_hotreload_transaction
    SOURCES
    hotreload_transaction_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_script_module_poll_cadence
    SOURCES
    script_module_poll_cadence_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_script_module_cache
    SOURCES
    script_module_cache_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_print_log
    SOURCES
    lua_print_log_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_service_namespaces
    SOURCES
    lua_service_namespaces_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/scripting/src
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_lua
    LABELS
    integration
)

# The Lua Language Server definitions written from the production VM;
# the file it leaves is what CI's language server check reads.
engine_add_test_executable(engine_integration_lua_definitions
    SOURCES
    lua_definitions_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_lua
    LABELS
    integration
)
target_compile_definitions(engine_integration_lua_definitions PRIVATE
    ENGINE_LUA_DEFINITIONS_OUT="${CMAKE_BINARY_DIR}/lua_definitions/engine.d.lua"
    ENGINE_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/lua_definitions)

engine_add_test_executable(engine_integration_lua_entity_argument_report
    SOURCES
    lua_entity_argument_report_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_component_views
    SOURCES
    lua_component_views_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    ${CMAKE_SOURCE_DIR}/scripting/src
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_lua
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_audio_source
    SOURCES
    lua_audio_source_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_audio
    engine_content
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_particle_emitter
    SOURCES
    lua_particle_emitter_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_content
    LABELS
    integration
)

engine_add_test_executable(engine_integration_script_table_capacity
    SOURCES
    script_table_capacity_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_script_path_ingress
    SOURCES
    script_path_ingress_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_timer
    SOURCES
    timer_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_camera
    SOURCES
    camera_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_camera_producer_removal
    SOURCES
    camera_producer_removal_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_camera_ingress_lua
    SOURCES
    camera_ingress_lua_test.cpp
    PRIVATE_DEPS
    engine_scripting
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_coroutine
    SOURCES
    coroutine_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_sandbox
    SOURCES
    sandbox_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_lua_hardening
    SOURCES
    lua_hardening_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_script_random
    SOURCES
    script_random_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

# ---- P1-M4-C / P1-M4-D: Async Streaming & LRU ----

engine_add_test_executable(engine_integration_async_load
    SOURCES
    async_load_test.cpp
    PRIVATE_DEPS
    engine_content
    LABELS
    integration
)

engine_add_test_executable(engine_integration_streaming_budget
    SOURCES
    streaming_budget_test.cpp
    PRIVATE_DEPS
    engine_content
    LABELS
    integration
)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(
        NAME engine_integration_tool_gates
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/test_tool_gates.py
    )
    set_tests_properties(
        engine_integration_tool_gates
        PROPERTIES LABELS integration
    )
endif()

if(ENGINE_BUILD_TOOLS)
    if(Python3_Interpreter_FOUND)
        # #351: an interrupted generator publish is never cooked as a
        # mixed generation (production gen_props.py + asset_packer).
        add_test(
            NAME engine_integration_generator_atomic_publish
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/tools/test_gen_publish.py
                $<TARGET_FILE:asset_packer>
        )
        set_tests_properties(
            engine_integration_generator_atomic_publish
            PROPERTIES LABELS integration
        )
    endif()

    add_test(
        NAME engine_integration_asset_packer_rejects_corrupt_texture
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DINPUT=${CMAKE_SOURCE_DIR}/tests/data/corrupt_texture.png"
            "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/corrupt_texture.asset"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_corrupt_texture_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_rejects_corrupt_texture
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_unclaimed_source
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/unclaimed_source_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_unclaimed_source_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_unclaimed_source
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_rejects_graph_option
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/graph_option_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_graph_option_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_rejects_graph_option
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_rejects_short_accessor
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DINPUT=${CMAKE_SOURCE_DIR}/tests/data/short_accessor.gltf"
            "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/short_accessor.mesh"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_short_accessor_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_rejects_short_accessor
        PROPERTIES LABELS integration
    )

    # Issue #526: an accessor with no bufferView is unbounded, so sizing a
    # buffer from its count wraps (heap overflow) or asks for terabytes.
    # Both fixtures carry the same defect; the small one proves the rule is
    # "cannot be bounded", not "the count is large".
    add_test(
        NAME engine_integration_asset_packer_rejects_unbounded_accessor
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DINPUT=${CMAKE_SOURCE_DIR}/tests/data/unbounded_accessor.gltf"
            "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/unbounded_accessor.mesh"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_unbounded_accessor_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_rejects_unbounded_accessor
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_rejects_unbounded_accessor_small
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DINPUT=${CMAKE_SOURCE_DIR}/tests/data/unbounded_accessor_small.gltf"
            "-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/unbounded_accessor_small.mesh"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_unbounded_accessor_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_rejects_unbounded_accessor_small
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_bin_dependency
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/bin_dep_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_bin_dependency_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_bin_dependency
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_absent_image
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DMULTI_GLTF=${CMAKE_SOURCE_DIR}/tests/data/multi_primitive.gltf"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/absent_image_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_absent_image_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_absent_image
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_many_deps
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/many_deps_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_many_deps_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_many_deps
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_cookmeta_labels
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/character.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/character.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/cookmeta_labels_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_cookmeta_labels_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_cookmeta_labels
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_uncooked_primitives
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DMULTI_GLTF=${CMAKE_SOURCE_DIR}/tests/data/multi_primitive.gltf"
            "-DSINGLE_GLTF=${CMAKE_SOURCE_DIR}/tests/data/hullless_triangle.gltf"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/uncooked_primitives_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_uncooked_primitives_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_uncooked_primitives
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_all_primitives
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DMULTI_GLTF=${CMAKE_SOURCE_DIR}/tests/data/multi_primitive.gltf"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/all_primitives_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_all_primitives_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_all_primitives
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_mesh_sections
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DMULTI_GLTF=${CMAKE_SOURCE_DIR}/tests/data/multi_primitive.gltf"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/mesh_sections_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_mesh_sections_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_mesh_sections
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_source_contents
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DMULTI_GLTF=${CMAKE_SOURCE_DIR}/tests/data/multi_primitive.gltf"
            "-DSINGLE_GLTF=${CMAKE_SOURCE_DIR}/tests/data/hullless_triangle.gltf"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/source_contents_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_source_contents_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_source_contents
        PROPERTIES LABELS integration
    )

    engine_add_executable_target(asset_model_prefab_host
        SOURCES
        model_prefab_check.cpp
        PRIVATE_DEPS
        engine_runtime
    )

    add_test(
        NAME engine_integration_asset_packer_model_prefab
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DHOST=$<TARGET_FILE:asset_model_prefab_host>"
            "-DHIERARCHY_GLTF=${CMAKE_SOURCE_DIR}/tests/data/model_hierarchy.gltf"
            "-DSKINNED_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/character.gltf"
            "-DSKINNED_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/character.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/model_prefab_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_model_prefab_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_model_prefab
        PROPERTIES LABELS integration
    )

    # The GPU host places the model the driver cooks into the sample
    # project; the driver removes it again.
    engine_add_executable_target(multi_material_model_gpu_host
        SOURCES
        multi_material_model_gpu_test.cpp
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_content
    )

    add_test(
        NAME engine_integration_multi_material_model_gpu
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DHOST=$<TARGET_FILE:multi_material_model_gpu_host>"
            "-DSOURCE_GLTF=${CMAKE_SOURCE_DIR}/tests/data/three_materials.gltf"
            "-DBUILD_ROOT=${CMAKE_BINARY_DIR}"
            "-DSOURCE_ROOT=${CMAKE_SOURCE_DIR}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/multi_material_model_gpu_test.cmake
    )
    set_tests_properties(
        engine_integration_multi_material_model_gpu
        PROPERTIES LABELS "gpu;integration"
        SKIP_REGULAR_EXPRESSION "SKIPPED:"
    )

    add_test(
        NAME engine_integration_asset_packer_malformed_sidecar
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/malformed_sidecar_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_malformed_sidecar_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_malformed_sidecar
        PROPERTIES LABELS integration
    )

    # A driver that reaches the Assets panel's real save entry point, so
    # the editor-to-cook test edits a setting the way an author does
    # rather than by writing the sidecar bytes itself.
    add_executable(editor_import_settings_writer
        editor_import_settings_writer.cpp)
    target_include_directories(editor_import_settings_writer PRIVATE
        ${CMAKE_SOURCE_DIR}/editor/src)
    target_link_libraries(editor_import_settings_writer PRIVATE
        engine_editor engine_content engine_core)

    add_test(
        NAME engine_integration_editor_settings_reach_cook
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSETTINGS_WRITER=$<TARGET_FILE:editor_import_settings_writer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/editor_settings_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/editor_settings_reach_cook_test.cmake
    )
    set_tests_properties(
        engine_integration_editor_settings_reach_cook
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_init_meta_hidden
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/init_meta_hidden_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_init_meta_hidden_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_init_meta_hidden
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_folder_settings
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/folder_settings_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_folder_settings_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_folder_settings
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_thumbnail_settings
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/thumb_settings_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_thumbnail_settings_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_thumbnail_settings
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_stale_hull_removed
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.bin"
            "-DHULLLESS_GLTF=${CMAKE_SOURCE_DIR}/tests/data/hullless_triangle.gltf"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/stale_hull_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_stale_hull_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_stale_hull_removed
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_stale_anim_removed
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/character.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/character.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/stale_anim_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_stale_anim_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_stale_anim_removed
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_missing_sidecar_recook
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/character.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/character.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/missing_sidecar_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_missing_sidecar_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_missing_sidecar_recook
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_new_identity_recook
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/new_identity_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_new_identity_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_new_identity_recook
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_renamed_source
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DMULTI_GLTF=${CMAKE_SOURCE_DIR}/tests/data/multi_primitive.gltf"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/renamed_source_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_renamed_source_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_renamed_source
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_renamed_set
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DMULTI_GLTF=${CMAKE_SOURCE_DIR}/tests/data/multi_primitive.gltf"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/renamed_set_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_renamed_set_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_renamed_set
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_split_set
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DMULTI_GLTF=${CMAKE_SOURCE_DIR}/tests/data/multi_primitive.gltf"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/split_set_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_split_set_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_split_set
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_legacy_stamp_recook
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/character.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/character.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/legacy_stamp_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_legacy_stamp_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_legacy_stamp_recook
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_platform_tag
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/platform_tag_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_platform_tag_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_platform_tag
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_orphan_sweep
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/orphan_sweep_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_orphan_sweep_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_orphan_sweep
        PROPERTIES
            LABELS integration
            # The delete-boundary case needs an unprivileged user; as root it
            # reports itself skipped rather than passing silently, so the
            # missing coverage is visible in the ctest summary.
            SKIP_REGULAR_EXPRESSION "SKIPPED:"
    )

    add_test(
        NAME engine_integration_asset_packer_double_cook
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/character.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/character.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/double_cook_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_double_cook_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_double_cook
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_packer_move
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DKIT_DIR=${CMAKE_SOURCE_DIR}/samples/island/assets/props"
            "-DGLB_DIR=${CMAKE_SOURCE_DIR}/engine_assets"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/asset_move_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_move_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_move
        PROPERTIES LABELS integration
    )

    engine_add_executable_target(asset_stale_load_host
        SOURCES
        asset_stale_load_test.cpp
        PRIVATE_DEPS
        engine_renderer
    )

    # The packer cooks and recooks a model whose material and prefab an
    # author edited, and the host loads the cooked mesh beside them.
    add_test(
        NAME engine_integration_asset_packer_authored_documents
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DHOST=$<TARGET_FILE:asset_stale_load_host>"
            "-DMODEL_GLTF=${CMAKE_SOURCE_DIR}/tests/data/model_hierarchy.gltf"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/authored_documents_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_packer_authored_documents_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_packer_authored_documents
        PROPERTIES LABELS integration
    )

    add_test(
        NAME engine_integration_asset_runtime_stale_warning
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSTALE_HOST=$<TARGET_FILE:asset_stale_load_host>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/runtime_stale_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_runtime_stale_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_runtime_stale_warning
        PROPERTIES LABELS integration
    )

    engine_add_executable_target(asset_stale_skeletal_load_host
        SOURCES
        asset_stale_skeletal_load_test.cpp
        PRIVATE_DEPS
        engine_runtime
    )

    add_test(
        NAME engine_integration_asset_runtime_stale_warning_skeletal
        COMMAND ${CMAKE_COMMAND}
            "-DASSET_PACKER=$<TARGET_FILE:asset_packer>"
            "-DSTALE_HOST=$<TARGET_FILE:asset_stale_skeletal_load_host>"
            "-DSRC_GLTF=${CMAKE_SOURCE_DIR}/samples/island/assets/character.gltf"
            "-DSRC_BIN=${CMAKE_SOURCE_DIR}/samples/island/assets/character.bin"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/runtime_stale_skeletal_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/asset_runtime_stale_skeletal_test.cmake
    )
    set_tests_properties(
        engine_integration_asset_runtime_stale_warning_skeletal
        PROPERTIES LABELS integration
    )
endif()

engine_add_executable_target(editor_asset_spawn_name_host
    SOURCES
    editor_asset_spawn_name_host.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/include
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
)

add_test(
    NAME engine_integration_editor_asset_spawn_name_truncation
    COMMAND ${CMAKE_COMMAND}
        "-DSPAWN_HOST=$<TARGET_FILE:editor_asset_spawn_name_host>"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/editor_asset_spawn_name_test.cmake
)
set_tests_properties(
    engine_integration_editor_asset_spawn_name_truncation
    PROPERTIES LABELS integration
)

engine_add_test_executable(engine_integration_editor_asset_selection
    SOURCES
    editor_asset_selection_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    engine_runtime
    engine_scripting
    engine_core
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
    LABELS
    integration
)

engine_add_test_executable(engine_integration_hotreload
    SOURCES
    hotreload_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_bindgen
    SOURCES
    bindgen_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_dap
    SOURCES
    dap_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

if(WIN32)
    target_link_libraries(engine_integration_dap PRIVATE ws2_32)
endif()

# ---- H-16 (#85): scene-transition reset protocol ----

engine_add_test_executable(engine_integration_scene_transition_reset
    SOURCES
    scene_transition_reset_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_renderer
    engine_core
    LABELS
    integration
)

# ---- #198: on_end_play dispatch on script-driven scene transitions ----

engine_add_test_executable(engine_integration_scene_transition_end_play
    SOURCES
    scene_transition_end_play_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_renderer
    engine_core
    LABELS
    integration
)

# ---- #346: scene commits retire the camera interpolation history ----

engine_add_test_executable(engine_integration_scene_commit_camera_history
    SOURCES
    scene_commit_camera_history_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_renderer
    LABELS
    integration
)

# ---- #450: one render submission draws one World content epoch ----

engine_add_test_executable(engine_integration_scene_commit_render_epoch
    SOURCES
    scene_commit_render_epoch_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_renderer
    LABELS
    integration
)

# ---- #451: a failed scene load is attempted once, not every frame ----

engine_add_test_executable(engine_integration_scene_load_failure_consumed
    SOURCES
    scene_load_failure_consumed_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_core
    LABELS
    integration
)

# ---- #120: injected frame-stage fatal must map to FatalFrame ----

engine_add_test_executable(engine_integration_run_fatal_frame
    SOURCES
    run_fatal_frame_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_engine_config_strings
    SOURCES
    engine_config_strings_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_project_open
    SOURCES
    project_open_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_content
    LABELS
    integration
)

engine_add_test_executable(engine_integration_project_save_scope
    SOURCES
    project_save_scope_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_save_corrupt_kept
    SOURCES
    save_corrupt_kept_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_gamepad_hotplug
    SOURCES
    gamepad_hotplug_test.cpp
    PRIVATE_DEPS
    # Builds native SDL events to drive input the way the platform does.
    ${ENGINE_SDL_TARGET}
    engine_runtime
    engine_scripting
    LABELS
    integration
)

# #578: a renderer backend that fails after the device came up must end the
# run as a fatal frame, not crash the editor overlay. SDL's dummy video
# driver gives a window with no native handle, which selects bgfx's Noop
# renderer, so the windowed bootstrap and the editor bridge come up without
# a display and the test runs in every CI lane.
engine_add_test_executable(engine_integration_renderer_backend_failure
    SOURCES
    renderer_backend_failure_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)
target_link_libraries(engine_integration_renderer_backend_failure PRIVATE
    $<LINK_LIBRARY:WHOLE_ARCHIVE,engine_editor>
)
set_tests_properties(engine_integration_renderer_backend_failure PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=dummy")

# A project opens behind the editor's loading screen, which names each
# stage and is what first shows the window; the hub shows none. Behind it
# wait the main window's own size and the panels laid out for it.
engine_add_test_executable(engine_integration_project_loading_screen
    SOURCES
    project_loading_screen_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)
target_link_libraries(engine_integration_project_loading_screen PRIVATE
    $<LINK_LIBRARY:WHOLE_ARCHIVE,engine_editor>
)
set_tests_properties(engine_integration_project_loading_screen PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=dummy")

# #1693: the Scene view's marks lie on what they mark in the frame they
# are drawn in, during Play and as an object is moved by hand.
engine_add_test_executable(engine_integration_editor_scene_marks
    SOURCES
    editor_scene_marks_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)
target_link_libraries(engine_integration_editor_scene_marks PRIVATE
    $<LINK_LIBRARY:WHOLE_ARCHIVE,engine_editor>
)
set_tests_properties(engine_integration_editor_scene_marks PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=dummy")

# The project hub draws no world: its Game view never renders. A gpu test,
# though the hub itself needs no device: its control, a project rendering
# its world, needs the cooked shaders and a device that runs them.
engine_add_test_executable(engine_integration_hub_draws_no_world_gpu
    SOURCES
    hub_draws_no_world_gpu_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    LABELS
    gpu;integration
)
target_link_libraries(engine_integration_hub_draws_no_world_gpu PRIVATE
    $<LINK_LIBRARY:WHOLE_ARCHIVE,engine_editor>
)
set_tests_properties(engine_integration_hub_draws_no_world_gpu PROPERTIES
    ENVIRONMENT "SDL_VIDEODRIVER=dummy")

# #518: a world at entity capacity survives a maximum catch-up frame.
engine_add_test_executable(engine_integration_pipeline_full_world_catchup
    SOURCES
    pipeline_full_world_catchup_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

# #519: draw-command overflow degrades the frame instead of ending the run.
engine_add_test_executable(engine_integration_pipeline_draw_overflow
    SOURCES
    pipeline_draw_overflow_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_core
    LABELS
    integration
)

# #569: draws and lights in one submission come from one mutation epoch.
engine_add_test_executable(engine_integration_pipeline_light_epoch
    SOURCES
    pipeline_light_epoch_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_hot_reload_cadence
    SOURCES
    pipeline_hot_reload_cadence_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_texture_hot_reload
    SOURCES
    pipeline_texture_hot_reload_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_core
    LABELS
    integration
)

# #1622: an agent's scene_open and scene_save act on the editor's document.
engine_add_test_executable(engine_integration_editor_agent_scene
    SOURCES
    editor_agent_scene_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/editor/src
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_editor
    engine_runtime
    engine_scripting
    engine_core
    COMPILE_DEFINITIONS
    SDL_MAIN_HANDLED
    LABELS
    integration
)

if(TARGET asset_packer)
    engine_add_test_executable(engine_integration_pipeline_mesh_hot_reload
        SOURCES
        pipeline_mesh_hot_reload_test.cpp
        PRIVATE_DEPS
        engine_runtime
        engine_renderer
        engine_content
        engine_core
        LABELS
        integration
    )
    target_compile_definitions(engine_integration_pipeline_mesh_hot_reload
        PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_SOURCE_GLTF="${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf")
    add_dependencies(engine_integration_pipeline_mesh_hot_reload asset_packer)

    engine_add_test_executable(engine_integration_editor_reimport
        SOURCES
        editor_reimport_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/src
        PRIVATE_DEPS
        engine_editor
        engine_runtime
        engine_renderer
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
        LABELS
        integration
    )
    target_compile_definitions(engine_integration_editor_reimport
        PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_SOURCE_GLTF="${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf")
    add_dependencies(engine_integration_editor_reimport asset_packer)

    engine_add_test_executable(engine_integration_editor_asset_import
        SOURCES
        editor_asset_import_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/src
        ${CMAKE_SOURCE_DIR}/runtime/src
        PRIVATE_DEPS
        engine_editor
        engine_runtime
        engine_renderer
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
        LABELS
        integration
    )
    target_compile_definitions(engine_integration_editor_asset_import
        PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_PROPS="${CMAKE_SOURCE_DIR}/samples/island/assets/props"
        ENGINE_TEST_MATERIALS_GLTF="${CMAKE_SOURCE_DIR}/tests/data/multi_primitive.gltf"
        ENGINE_TEST_SOURCE_GLB="${CMAKE_SOURCE_DIR}/engine_assets/triangle.glb")
    add_dependencies(engine_integration_editor_asset_import asset_packer)

    engine_add_test_executable(engine_integration_editor_asset_copies
        SOURCES
        editor_asset_copies_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/src
        ${CMAKE_SOURCE_DIR}/runtime/src
        PRIVATE_DEPS
        engine_editor
        engine_runtime
        engine_renderer
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
        LABELS
        integration
    )
    target_compile_definitions(engine_integration_editor_asset_copies
        PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_PROPS="${CMAKE_SOURCE_DIR}/samples/island/assets/props"
        ENGINE_TEST_MATERIALS_GLTF="${CMAKE_SOURCE_DIR}/tests/data/multi_primitive.gltf")
    add_dependencies(engine_integration_editor_asset_copies asset_packer)

    engine_add_test_executable(engine_integration_editor_asset_changes
        SOURCES
        editor_asset_changes_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/src
        ${CMAKE_SOURCE_DIR}/runtime/src
        PRIVATE_DEPS
        engine_editor
        engine_runtime
        engine_renderer
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
        LABELS
        integration
    )
    target_compile_definitions(engine_integration_editor_asset_changes
        PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_PROPS="${CMAKE_SOURCE_DIR}/samples/island/assets/props"
        ENGINE_TEST_MATERIALS_GLTF="${CMAKE_SOURCE_DIR}/tests/data/multi_primitive.gltf")
    add_dependencies(engine_integration_editor_asset_changes asset_packer)

    engine_add_test_executable(engine_integration_editor_import_restart
        SOURCES
        editor_import_restart_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/src
        ${CMAKE_SOURCE_DIR}/runtime/src
        PRIVATE_DEPS
        engine_editor
        engine_runtime
        engine_renderer
        engine_audio
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
        LABELS
        integration
    )
    target_compile_definitions(engine_integration_editor_import_restart
        PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_PROPS="${CMAKE_SOURCE_DIR}/samples/island/assets/props"
        ENGINE_TEST_MATERIALS_GLTF="${CMAKE_SOURCE_DIR}/tests/data/multi_primitive.gltf"
        ENGINE_TEST_SOUND="${CMAKE_SOURCE_DIR}/samples/island/assets/sounds/alarm.wav")
    add_dependencies(engine_integration_editor_import_restart asset_packer)

    engine_add_test_executable(engine_integration_editor_asset_move
        SOURCES
        editor_asset_move_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/src
        PRIVATE_DEPS
        engine_editor
        engine_runtime
        engine_renderer
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
        LABELS
        integration
    )
    target_compile_definitions(engine_integration_editor_asset_move
        PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_SOURCE_GLTF="${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf")
    add_dependencies(engine_integration_editor_asset_move asset_packer)

    engine_add_test_executable(engine_integration_editor_asset_rename
        SOURCES
        editor_asset_rename_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/src
        PRIVATE_DEPS
        engine_editor
        engine_runtime
        engine_renderer
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
        LABELS
        integration
    )
    target_compile_definitions(engine_integration_editor_asset_rename
        PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_SOURCE_GLTF="${CMAKE_SOURCE_DIR}/samples/island/assets/props/coin.gltf")
    add_dependencies(engine_integration_editor_asset_rename asset_packer)

    engine_add_test_executable(engine_integration_editor_open_asset_move
        SOURCES
        editor_open_asset_move_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/src
        ${CMAKE_SOURCE_DIR}/runtime/src
        PRIVATE_DEPS
        engine_editor
        engine_runtime
        engine_renderer
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
        LABELS
        integration
    )
    target_compile_definitions(engine_integration_editor_open_asset_move
        PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>")
    add_dependencies(engine_integration_editor_open_asset_move asset_packer)

    engine_add_test_executable(engine_integration_editor_outside_move
        SOURCES
        editor_outside_move_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/src
        PRIVATE_DEPS
        engine_editor
        engine_runtime
        engine_renderer
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
        LABELS
        integration
    )

    engine_add_test_executable(engine_integration_editor_asset_settle
        SOURCES
        editor_asset_settle_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/src
        ${CMAKE_SOURCE_DIR}/runtime/src
        PRIVATE_DEPS
        engine_editor
        engine_runtime
        engine_renderer
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
        LABELS
        integration
    )
    target_compile_definitions(engine_integration_editor_asset_settle
        PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_PROPS="${CMAKE_SOURCE_DIR}/samples/island/assets/props")
    add_dependencies(engine_integration_editor_asset_settle asset_packer)

    engine_add_test_executable(engine_integration_editor_surface_cook
        SOURCES
        editor_surface_cook_test.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/src
        PRIVATE_DEPS
        engine_editor
        engine_runtime
        engine_renderer
        engine_content
        engine_core
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
        LABELS
        integration
    )
    target_compile_definitions(engine_integration_editor_surface_cook
        PRIVATE
        ENGINE_TEST_ASSET_PACKER="$<TARGET_FILE:asset_packer>"
        ENGINE_TEST_FAKE_SHADERC="$<TARGET_FILE:engine_test_fake_shaderc>"
        ENGINE_TEST_SURFACE="${CMAKE_SOURCE_DIR}/tests/data/soft_toon.surface")
    add_dependencies(engine_integration_editor_surface_cook asset_packer
        engine_test_fake_shaderc)
    # The same rename through the compiler this build made, where it made
    # one: the packer finds it, and the headers a shader includes, beside
    # itself.
    if(TARGET shaderc)
        add_dependencies(engine_integration_editor_surface_cook shaderc)
        add_test(NAME engine_integration_editor_surface_shipped_tools
            COMMAND engine_integration_editor_surface_cook --shipped-tools)
        set_tests_properties(engine_integration_editor_surface_shipped_tools
            PROPERTIES LABELS integration)
    endif()
endif()

engine_add_test_executable(engine_integration_scene_environment
    SOURCES
    scene_environment_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_texture_release
    SOURCES
    pipeline_texture_release_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_memory_report
    SOURCES
    pipeline_memory_report_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_offscreen_caster
    SOURCES
    pipeline_offscreen_caster_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_reflection_probe
    SOURCES
    pipeline_reflection_probe_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_camera_step_cadence
    SOURCES
    pipeline_camera_step_cadence_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_core
    LABELS
    integration
)

engine_add_test_executable(engine_integration_pipeline_camera_publish
    SOURCES
    pipeline_camera_publish_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_core
    LABELS
    integration
)
set_tests_properties(engine_integration_pipeline_camera_step_cadence PROPERTIES
    SKIP_REGULAR_EXPRESSION "SKIPPED:")

engine_add_test_executable(engine_integration_pipeline_interpolation_history
    SOURCES
    pipeline_interpolation_history_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_core
    LABELS
    integration
)
engine_add_test_executable(engine_integration_render_prep_shading_model
    SOURCES
    render_prep_shading_model_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_render_prep_alpha_mode
    SOURCES
    render_prep_alpha_mode_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_render_prep_depth_order
    SOURCES
    render_prep_depth_order_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_render_prep_mesh_bounds
    SOURCES
    render_prep_mesh_bounds_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_render_prep_layers
    SOURCES
    render_prep_layers_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_render_prep_scatter
    SOURCES
    render_prep_scatter_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_render_prep_mesh_sections
    SOURCES
    render_prep_mesh_sections_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_render_prep_motion
    SOURCES
    render_prep_motion_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_render_prep_between_steps
    SOURCES
    render_prep_between_steps_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_carried_between_steps
    SOURCES
    carried_between_steps_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_carried_particles
    SOURCES
    carried_particles_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/scripting/src
    PRIVATE_DEPS
    engine_runtime
    engine_scripting
    LABELS
    integration
)

engine_add_test_executable(engine_integration_mirrored_carrier
    SOURCES
    mirrored_carrier_test.cpp
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_SOURCE_DIR}/runtime/src
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

engine_add_test_executable(engine_integration_draw_order_thread_count
    SOURCES
    draw_order_thread_count_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

# The player, through the real binary: the sample plays and exits 0, and
# a missing project, a bad option or a broken startup scene is refused
# with its exit code and reason (player_executable_test.cmake).
if(TARGET engine_player AND NOT ENGINE_TARGET_PLATFORM STREQUAL "Web")
    add_test(NAME engine_player_executable
        COMMAND ${CMAKE_COMMAND}
            "-DPLAYER=$<TARGET_FILE:engine_player>"
            "-DSAMPLE=${ENGINE_SAMPLE_PROJECT_OUTPUT_DIR}"
            "-DSAMPLE_SOURCE=${ENGINE_SAMPLE_PROJECT_SOURCE_DIR}"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/player_executable_test"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/player_executable_test.cmake)
    # No ENGINE_ROOT: the player finds the engine content and the sample
    # the way a user's launch does, beside its executable or, on macOS,
    # beside its .app bundle.
    set_tests_properties(engine_player_executable
        PROPERTIES LABELS integration TIMEOUT 300)
endif()

# The player serving MCP over stdio, through the real binary: an agent's
# requests get one response line each and the player stops when its input
# closes (player_mcp_test.cmake).
if(TARGET engine_player AND NOT ENGINE_TARGET_PLATFORM STREQUAL "Web")
    add_test(NAME engine_player_mcp_stdio
        COMMAND ${CMAKE_COMMAND}
            "-DPLAYER=$<TARGET_FILE:engine_player>"
            "-DSAMPLE=${ENGINE_SAMPLE_PROJECT_OUTPUT_DIR}"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/player_mcp_test"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/player_mcp_test.cmake)
    set_tests_properties(engine_player_mcp_stdio
        PROPERTIES LABELS integration TIMEOUT 300
        ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
    # An agent captures a frame from a windowed player through MCP
    # (player_mcp_capture_gpu_test.cmake).
    add_test(NAME engine_player_mcp_capture_gpu
        COMMAND ${CMAKE_COMMAND}
            "-DPLAYER=$<TARGET_FILE:engine_player>"
            "-DSAMPLE=${ENGINE_SAMPLE_PROJECT_OUTPUT_DIR}"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/player_mcp_capture_test"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/player_mcp_capture_gpu_test.cmake)
    set_tests_properties(engine_player_mcp_capture_gpu
        PROPERTIES LABELS "gpu;integration" TIMEOUT 300
        SKIP_REGULAR_EXPRESSION "SKIPPED:"
        ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
    # The player serves MCP on a loopback port with --mcp-port
    # (player_mcp_port_test.cmake).
    add_test(NAME engine_player_mcp_port
        COMMAND ${CMAKE_COMMAND}
            "-DPLAYER=$<TARGET_FILE:engine_player>"
            "-DSAMPLE=${ENGINE_SAMPLE_PROJECT_OUTPUT_DIR}"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/player_mcp_port_test"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/player_mcp_port_test.cmake)
    set_tests_properties(engine_player_mcp_port
        PROPERTIES LABELS integration TIMEOUT 300
        ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
    # The relay an agent harness starts, through the real binaries
    # (mcp_relay_test.cmake).
    if(TARGET engine_mcp)
        add_test(NAME engine_mcp_relay
            COMMAND ${CMAKE_COMMAND}
                "-DRELAY=$<TARGET_FILE:engine_mcp>"
                "-DPLAYER=$<TARGET_FILE:engine_player>"
                "-DSAMPLE=${ENGINE_SAMPLE_PROJECT_OUTPUT_DIR}"
                "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/mcp_relay_test"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/mcp_relay_test.cmake)
        set_tests_properties(engine_mcp_relay
            PROPERTIES LABELS integration TIMEOUT 600
            ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
        # The editor opens a window, so this case runs where one can.
        if(TARGET engine_editor_app)
            add_test(NAME engine_mcp_relay_editor
                COMMAND ${CMAKE_COMMAND}
                    "-DRELAY=$<TARGET_FILE:engine_mcp>"
                    "-DPLAYER=$<TARGET_FILE:engine_player>"
                    "-DEDITOR=$<TARGET_FILE:engine_editor_app>"
                    "-DSAMPLE=${ENGINE_SAMPLE_PROJECT_OUTPUT_DIR}"
                    "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/mcp_relay_editor_test"
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/mcp_relay_test.cmake)
            set_tests_properties(engine_mcp_relay_editor
                PROPERTIES LABELS "window;integration" TIMEOUT 600
                SKIP_REGULAR_EXPRESSION "SKIPPED:"
                ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
            # An agent opens and saves scenes in the editor
            # (editor_mcp_scene_test.cmake, #1622).
            add_test(NAME engine_editor_mcp_scene
                COMMAND ${CMAKE_COMMAND}
                    "-DRELAY=$<TARGET_FILE:engine_mcp>"
                    "-DEDITOR=$<TARGET_FILE:engine_editor_app>"
                    "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/editor_mcp_scene_test"
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/editor_mcp_scene_test.cmake)
            set_tests_properties(engine_editor_mcp_scene
                PROPERTIES LABELS "window;integration" TIMEOUT 600
                SKIP_REGULAR_EXPRESSION "SKIPPED:"
                ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
        endif()
    endif()
    # An agent builds, saves and reopens a scene through MCP
    # (player_mcp_scene_test.cmake).
    add_test(NAME engine_player_mcp_scene
        COMMAND ${CMAKE_COMMAND}
            "-DPLAYER=$<TARGET_FILE:engine_player>"
            "-DSAMPLE_SOURCE=${ENGINE_SAMPLE_PROJECT_SOURCE_DIR}"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/player_mcp_scene_test"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/player_mcp_scene_test.cmake)
    set_tests_properties(engine_player_mcp_scene
        PROPERTIES LABELS integration TIMEOUT 600
        ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
    # An agent edits, plays and checks, then repeats, through MCP
    # (player_mcp_agent_loop_test.cmake).
    add_test(NAME engine_player_mcp_agent_loop
        COMMAND ${CMAKE_COMMAND}
            "-DPLAYER=$<TARGET_FILE:engine_player>"
            "-DSAMPLE_SOURCE=${ENGINE_SAMPLE_PROJECT_SOURCE_DIR}"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/player_mcp_agent_loop_test"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/player_mcp_agent_loop_test.cmake)
    set_tests_properties(engine_player_mcp_agent_loop
        PROPERTIES LABELS integration TIMEOUT 600
        ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
    # An agent plays, pauses and stops an Audio Source through MCP
    # (player_mcp_audio_source_test.cmake).
    add_test(NAME engine_player_mcp_audio_source
        COMMAND ${CMAKE_COMMAND}
            "-DPLAYER=$<TARGET_FILE:engine_player>"
            "-DSAMPLE_SOURCE=${ENGINE_SAMPLE_PROJECT_SOURCE_DIR}"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/player_mcp_audio_source_test"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/player_mcp_audio_source_test.cmake)
    set_tests_properties(engine_player_mcp_audio_source
        PROPERTIES LABELS integration TIMEOUT 600
        ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
    # An agent plays, stops and clears a Particle Emitter through MCP
    # (player_mcp_particle_emitter_test.cmake).
    add_test(NAME engine_player_mcp_particle_emitter
        COMMAND ${CMAKE_COMMAND}
            "-DPLAYER=$<TARGET_FILE:engine_player>"
            "-DSAMPLE_SOURCE=${ENGINE_SAMPLE_PROJECT_SOURCE_DIR}"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/player_mcp_particle_emitter_test"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/player_mcp_particle_emitter_test.cmake)
    set_tests_properties(engine_player_mcp_particle_emitter
        PROPERTIES LABELS integration TIMEOUT 600
        ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
    # An agent lists the project's scenes through MCP
    # (player_mcp_scenes_test.cmake).
    add_test(NAME engine_player_mcp_scenes
        COMMAND ${CMAKE_COMMAND}
            "-DPLAYER=$<TARGET_FILE:engine_player>"
            "-DSAMPLE_SOURCE=${ENGINE_SAMPLE_PROJECT_SOURCE_DIR}"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/player_mcp_scenes_test"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/player_mcp_scenes_test.cmake)
    set_tests_properties(engine_player_mcp_scenes
        PROPERTIES LABELS integration TIMEOUT 600
        ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
    # An agent plays the coin run step by step through MCP, twice, and gets
    # the same state hash (player_mcp_coin_run_test.cmake).
    add_test(NAME engine_player_mcp_coin_run
        COMMAND ${CMAKE_COMMAND}
            "-DPLAYER=$<TARGET_FILE:engine_player>"
            "-DSAMPLE_SOURCE=${ENGINE_SAMPLE_PROJECT_SOURCE_DIR}"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/player_mcp_coin_run_test"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/player_mcp_coin_run_test.cmake)
    set_tests_properties(engine_player_mcp_coin_run
        PROPERTIES LABELS integration TIMEOUT 900
        ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
endif()

# engine_validate's command line, through the real binary: a clean scene
# passes, and an unknown option, a missing value and no scene at all are
# usage errors (exit 2), never a silent run on the wrong input.
if(TARGET engine_validate)
    add_test(NAME engine_validate_cli_accepts_scene
        COMMAND $<TARGET_FILE:engine_validate> --assets assets assets/main.scene
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/samples/island)
    add_test(NAME engine_validate_cli_refuses_unknown_option
        COMMAND $<TARGET_FILE:engine_validate> --asets assets assets/main.scene
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/samples/island)
    add_test(NAME engine_validate_cli_refuses_missing_value
        COMMAND $<TARGET_FILE:engine_validate> assets/main.scene --assets
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/samples/island)
    add_test(NAME engine_validate_cli_refuses_no_scene
        COMMAND $<TARGET_FILE:engine_validate> --assets assets
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/samples/island)
    set_tests_properties(
        engine_validate_cli_refuses_unknown_option
        PROPERTIES PASS_REGULAR_EXPRESSION "--asets: unknown option")
    set_tests_properties(
        engine_validate_cli_refuses_missing_value
        PROPERTIES PASS_REGULAR_EXPRESSION "--assets: option needs a value")
    set_tests_properties(
        engine_validate_cli_refuses_no_scene
        PROPERTIES PASS_REGULAR_EXPRESSION "usage: engine_validate")
    set_tests_properties(
        engine_validate_cli_accepts_scene
        engine_validate_cli_refuses_unknown_option
        engine_validate_cli_refuses_missing_value
        engine_validate_cli_refuses_no_scene
        PROPERTIES LABELS "integration" TIMEOUT 60)
endif()

# engine_validate --project opens the sample project through open_project
# and validates every scene it lists; a path holding no project is a usage
# error.
if(TARGET engine_validate)
    add_test(NAME engine_validate_cli_validates_project
        COMMAND $<TARGET_FILE:engine_validate>
            --project ${CMAKE_SOURCE_DIR}/samples/island)
    add_test(NAME engine_validate_cli_refuses_missing_project
        COMMAND $<TARGET_FILE:engine_validate>
            --project ${CMAKE_BINARY_DIR}/engine_validate_no_project)
    # Exit 0 means every mount indexed cleanly and every listed scene
    # loaded with every reference resolving.
    set_tests_properties(engine_validate_cli_validates_project
        PROPERTIES FAIL_REGULAR_EXPRESSION
            "did not load|does not index cleanly|[1-9][0-9]* finding\\(s\\)")
    set_tests_properties(engine_validate_cli_refuses_missing_project
        PROPERTIES PASS_REGULAR_EXPRESSION "no project found")
    # --list-dependencies prints each scene's dependency closure from the
    # catalog's document edges: a script by path, a controller's clips by
    # path through the controller, and materials by reference.
    add_test(NAME engine_validate_cli_lists_dependencies
        COMMAND $<TARGET_FILE:engine_validate> --list-dependencies
            --project ${CMAKE_SOURCE_DIR}/samples/island)
    set_tests_properties(engine_validate_cli_lists_dependencies
        PROPERTIES PASS_REGULAR_EXPRESSION
            "dependency assets/coin_run.scene assets/scripts/island_player.lua.*dependency assets/coin_run.scene assets/character.animctrl.*dependency assets/coin_run.scene assets/character.idle.anim.*dependency assets/shading_models.scene assets/materials/pbr_example.mat"
        FAIL_REGULAR_EXPRESSION
            "did not load|does not index cleanly|[1-9][0-9]* finding\\(s\\)|[1-9][0-9]* documents not indexed")
    # A scene naming a material, a mesh and an environment the catalog does
    # not hold, and a mesh reference that names a scene: each is named, and
    # the tool fails. The built-in cube it also names resolves.
    set(_validate_data ${CMAKE_SOURCE_DIR}/tests/data/validate)
    add_test(NAME engine_validate_cli_names_dangling_asset_refs
        COMMAND $<TARGET_FILE:engine_validate>
            --assets ${_validate_data}/dangling
            ${_validate_data}/dangling/broken.scene)
    set_tests_properties(engine_validate_cli_names_dangling_asset_refs
        PROPERTIES PASS_REGULAR_EXPRESSION
            "missing_material 1111.*missing_mesh 2222.*missing_environment 3333.*wrong_asset_type 5a1d.*4 finding")
    add_test(NAME engine_validate_cli_fails_dangling_asset_refs
        COMMAND $<TARGET_FILE:engine_validate>
            --assets ${_validate_data}/dangling
            ${_validate_data}/dangling/broken.scene)
    # A content file with no sidecar has no identity: the mount does not
    # index cleanly, and that fails the tool although the scene is clean.
    add_test(NAME engine_validate_cli_names_unindexed_mount
        COMMAND $<TARGET_FILE:engine_validate>
            --assets ${_validate_data}/unidentified
            ${_validate_data}/unidentified/clean.scene)
    set_tests_properties(engine_validate_cli_names_unindexed_mount
        PROPERTIES PASS_REGULAR_EXPRESSION "does not index cleanly")
    add_test(NAME engine_validate_cli_fails_unindexed_mount
        COMMAND $<TARGET_FILE:engine_validate>
            --assets ${_validate_data}/unidentified
            ${_validate_data}/unidentified/clean.scene)
    # A prefab naming a mesh, a material naming a texture and an animation
    # controller naming a skeleton and clip that do not exist: each goes
    # through its own loader, is named with its code, and fails the tool
    # although the scene given is clean.
    add_test(NAME engine_validate_cli_names_dangling_document_refs
        COMMAND $<TARGET_FILE:engine_validate>
            --assets ${_validate_data}/documents
            ${_validate_data}/documents/clean.scene)
    set_tests_properties(engine_validate_cli_names_dangling_document_refs
        PROPERTIES PASS_REGULAR_EXPRESSION
            "checking 1 prefab\\(s\\), 1 material\\(s\\) and 1 animation controller\\(s\\).*barrel.mat: error: unloadable_material .*55555555.*crate.prefab: warning: missing_mesh 44444444.*walker.animctrl: error: unloadable_controller ")
    add_test(NAME engine_validate_cli_fails_dangling_document_refs
        COMMAND $<TARGET_FILE:engine_validate>
            --assets ${_validate_data}/documents
            ${_validate_data}/documents/clean.scene)
    set_tests_properties(
        engine_validate_cli_fails_dangling_asset_refs
        engine_validate_cli_fails_unindexed_mount
        engine_validate_cli_fails_dangling_document_refs
        PROPERTIES WILL_FAIL TRUE)
    set_tests_properties(
        engine_validate_cli_validates_project
        engine_validate_cli_refuses_missing_project
        engine_validate_cli_names_dangling_asset_refs
        engine_validate_cli_fails_dangling_asset_refs
        engine_validate_cli_names_unindexed_mount
        engine_validate_cli_fails_unindexed_mount
        engine_validate_cli_names_dangling_document_refs
        engine_validate_cli_fails_dangling_document_refs
        PROPERTIES LABELS "integration" TIMEOUT 60
            ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")

    # --bake-navmesh writes what the editor's Bake button writes, and
    # --check-navmesh refuses a mesh its level has moved away from.
    engine_add_executable_target(editor_nav_mesh_bake_probe
        SOURCES
        editor_nav_mesh_bake_probe.cpp
        PRIVATE_INCLUDE_DIRS
        ${CMAKE_SOURCE_DIR}/editor/include
        ${CMAKE_SOURCE_DIR}/editor/src
        ${CMAKE_SOURCE_DIR}/runtime/src
        PRIVATE_DEPS
        engine_editor
        COMPILE_DEFINITIONS
        SDL_MAIN_HANDLED
    )
    add_test(NAME engine_integration_engine_validate_navmesh
        COMMAND ${CMAKE_COMMAND}
            "-DVALIDATE=$<TARGET_FILE:engine_validate>"
            "-DPROBE=$<TARGET_FILE:editor_nav_mesh_bake_probe>"
            "-DWORKDIR=${CMAKE_CURRENT_BINARY_DIR}/engine_validate_navmesh_work"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/engine_validate_navmesh_test.cmake)
    set_tests_properties(engine_integration_engine_validate_navmesh
        PROPERTIES LABELS "integration" TIMEOUT 120
            ENVIRONMENT "ENGINE_ROOT=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}")
endif()

# Every committed scene, prefab and material is what the engine writes.
engine_add_test_executable(engine_integration_canonical_documents
    SOURCES
    canonical_documents_test.cpp
    PRIVATE_DEPS
    engine_runtime
    engine_renderer
    engine_content
    engine_core
    COMPILE_DEFINITIONS
    "ENGINE_SOURCE_ROOT=\"${CMAKE_SOURCE_DIR}\""
    LABELS
    integration
)

engine_add_test_executable(engine_integration_persistent_id_policy
    SOURCES
    persistent_id_policy_test.cpp
    PRIVATE_DEPS
    engine_runtime
    LABELS
    integration
)

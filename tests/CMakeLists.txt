# Builds the engine's test suites.

# Every suite may use the hooks a module gives its tests
# (engine_add_test_hooks in cmake/EngineHelpers.cmake).
get_property(engine_test_hook_dirs GLOBAL PROPERTY ENGINE_TEST_HOOK_DIRS)
include_directories(${engine_test_hook_dirs})

add_subdirectory(unit)
add_subdirectory(integration)
add_subdirectory(smoke)
add_subdirectory(benchmark)
add_subdirectory(cmake_configure)

# Everything the suites without an integration, gpu or benchmark label run:
# tests/unit's programs, with what they start, and the validator.
get_property(engine_unit_programs DIRECTORY unit PROPERTY BUILDSYSTEM_TARGETS)
add_custom_target(engine_unit_tests)
add_dependencies(engine_unit_tests ${engine_unit_programs})
if(TARGET engine_validate)
    add_dependencies(engine_unit_tests engine_validate)
endif()

# What the sanitizer lanes run besides, by the label `sanitized`: the frame
# pipeline a game runs, headless and with its worker threads, where the races
# and the bad memory are that no part shows on its own. A few suites and not
# all of integration/, because each program links the whole engine (48 MB
# instrumented) and all of them outgrow a runner's disk. A suite belongs here
# when it drives threads or lifetimes that the ones below do not.
set(ENGINE_SANITIZED_SUITES
    # The same World and the same draws, whatever the number of workers.
    engine_integration_determinism
    engine_integration_thread_count_determinism
    engine_integration_draw_order_thread_count
    engine_integration_scheduler_stress
    engine_integration_pipeline_cpu_times
    engine_integration_pipeline_full_world_catchup
    engine_integration_pipeline_draw_overflow
    engine_integration_tri_mesh_pipeline
    # Assets that arrive from another thread, and are replaced in use.
    engine_integration_async_load
    engine_integration_streaming_budget
    engine_integration_pipeline_texture_hot_reload
    engine_integration_pipeline_texture_release
    # A World replaced between two frames.
    engine_integration_acceptance_sequence
    engine_integration_coin_run_acceptance
    engine_integration_scene_flow
    engine_integration_scene_transition_reset
    engine_integration_hotreload_transaction
    # The end of a run, and the next one in the same process.
    engine_integration_pipeline_lifetime
    engine_integration_player_mode
    engine_integration_quit_end_play
    engine_integration_texture_owner_shutdown_order)
if(TARGET asset_packer)
    # It cooks the mesh it replaces, so a build without the tools has none.
    list(APPEND ENGINE_SANITIZED_SUITES
        engine_integration_pipeline_mesh_hot_reload)
endif()
set_property(TEST ${ENGINE_SANITIZED_SUITES} DIRECTORY integration
    APPEND PROPERTY LABELS sanitized)
# With the project and the engine content that these load.
add_custom_target(engine_sanitized_tests)
add_dependencies(engine_sanitized_tests
    engine_unit_tests ${ENGINE_SANITIZED_SUITES}
    copy_engine_assets copy_sample_project)

# Every test reads and writes per-user data (editor layout, recent lists,
# per-project save slots) under a directory of its own in the build tree,
# never the developer's: the platform save base follows XDG_DATA_HOME on
# Linux, APPDATA on Windows and HOME on macOS (build_save_base in
# core/src/platform_os_posix.cpp and platform_os_windows.cpp). Applied
# after every suite here is registered, so no test in any of them can miss
# it; APPEND keeps an ENVIRONMENT_MODIFICATION a suite sets itself. A test
# binary run outside ctest still uses the real directory.
if(APPLE)
    set(ENGINE_TEST_USER_DATA_VARIABLE HOME)
elseif(WIN32)
    set(ENGINE_TEST_USER_DATA_VARIABLE APPDATA)
else()
    set(ENGINE_TEST_USER_DATA_VARIABLE XDG_DATA_HOME)
endif()
get_property(test_suites DIRECTORY PROPERTY SUBDIRECTORIES)
foreach(suite IN LISTS test_suites)
    get_property(suite_tests DIRECTORY ${suite} PROPERTY TESTS)
    foreach(test_name IN LISTS suite_tests)
        set_property(TEST ${test_name} DIRECTORY ${suite} APPEND PROPERTY
            ENVIRONMENT_MODIFICATION
            "${ENGINE_TEST_USER_DATA_VARIABLE}=set:${CMAKE_BINARY_DIR}/test_user_data/${test_name}")
    endforeach()
endforeach()

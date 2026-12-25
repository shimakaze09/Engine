# Configures core build settings for the Engine repository.

# Generates the engine package/version and build identity header. The
# module's public include dir carries the generated tree so
# `#include "engine/core/engine_version.h"` resolves the same way whether
# the header is hand-written or generated.
#
# Written at build time, not here: the recorded source revision has to be
# the one being built, and a configure-time revision goes stale as soon as
# anyone commits without re-running CMake. The script rewrites the header
# only when its content changed, so an unchanged HEAD costs one git call
# and no recompilation.
set(ENGINE_BUILD_INFO_HEADER
    ${CMAKE_CURRENT_BINARY_DIR}/generated/engine/core/engine_version.h)

if(CMAKE_BUILD_TYPE)
    set(engine_build_type "${CMAKE_BUILD_TYPE}")
else()
    set(engine_build_type "Unspecified")
endif()

# The float flags this build actually compiled with, kept beside the ones
# set in the root CMakeLists so a determinism report names them.
if(MSVC)
    set(engine_build_float "fp:precise")
else()
    set(engine_build_float "ffp-contract=off,fno-fast-math")
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        set(engine_build_float "${engine_build_float},fexcess-precision=standard")
    endif()
endif()

set(engine_build_info_args
    "-DTEMPLATE=${CMAKE_CURRENT_SOURCE_DIR}/include/engine/core/engine_version.h.in"
    "-DOUTPUT=${ENGINE_BUILD_INFO_HEADER}"
    "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
    "-DPROJECT_VERSION=${PROJECT_VERSION}"
    "-DPROJECT_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}"
    "-DPROJECT_VERSION_MINOR=${PROJECT_VERSION_MINOR}"
    "-DPROJECT_VERSION_PATCH=${PROJECT_VERSION_PATCH}"
    "-DENGINE_BUILD_COMPILER=${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
    "-DENGINE_BUILD_TYPE=${engine_build_type}"
    "-DENGINE_BUILD_PLATFORM=${CMAKE_SYSTEM_NAME}"
    "-DENGINE_BUILD_FLOAT=${engine_build_float}"
)

# Also run once now, so the header exists for the first configure of a
# fresh build tree and for tooling that reads it without building.
execute_process(
    COMMAND ${CMAKE_COMMAND} ${engine_build_info_args}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/generate_build_info.cmake
    RESULT_VARIABLE engine_build_info_result
)
if(NOT engine_build_info_result EQUAL 0)
    message(FATAL_ERROR
        "failed to generate engine_version.h (${engine_build_info_result})")
endif()

add_custom_target(engine_build_info ALL
    COMMAND ${CMAKE_COMMAND} ${engine_build_info_args}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/generate_build_info.cmake
    BYPRODUCTS ${ENGINE_BUILD_INFO_HEADER}
    COMMENT "Recording the build identity"
    VERBATIM
)

# The OS services that do not use SDL (environment, random bytes, a display
# adapter's driver version, process memory, console attach, the save-base
# directory, the loopback socket, what a native window frame adds to SDL's
# borderless window) are one file per OS, chosen here so no source branches
# on _WIN32 for them. Every non-Windows target, Emscripten and Apple
# included, takes the POSIX file.
if(WIN32)
    set(ENGINE_CORE_PLATFORM_OS_SOURCE src/platform_os_windows.cpp)
    set(ENGINE_CORE_SOCKET_SOURCE src/loopback_socket_windows.cpp)
    set(ENGINE_CORE_FRAME_OS_SOURCE src/platform_frame_windows.cpp)
    set(ENGINE_CORE_PROCESS_SOURCE src/platform_process_windows.cpp)
else()
    set(ENGINE_CORE_PLATFORM_OS_SOURCE src/platform_os_posix.cpp)
    set(ENGINE_CORE_SOCKET_SOURCE src/loopback_socket_posix.cpp)
    set(ENGINE_CORE_FRAME_OS_SOURCE src/platform_frame_posix.cpp)
    set(ENGINE_CORE_PROCESS_SOURCE src/platform_process_sdl.cpp)
endif()

engine_add_module_library(engine_core
    SOURCES
    src/app_content.cpp
    src/app_icon.cpp
    src/asset_identity.cpp
    src/assertion.cpp
    src/bootstrap.cpp
    src/command_line.cpp
    src/console.cpp
    src/crash_report.cpp
    src/fatal_exit.cpp
    src/cvar.cpp
    src/text_parse.cpp
    src/debug_draw.cpp
    src/durable_replace.cpp
    src/engine_stats.cpp
    src/file_read.cpp
    src/mem_tracker.cpp
    src/input.cpp
    src/input_log.cpp
    src/input_map.cpp
    src/input_map_document.cpp
    src/input_state.cpp
    src/atomic_file.cpp
    src/json.cpp
    src/json_escape.cpp
    src/json_edit.cpp
    src/native_thread.cpp
    src/job_system.cpp
    src/thread_index.cpp
    src/linear_allocator.cpp
    src/key_names.cpp
    src/diagnostic.cpp
    src/log_journal.cpp
    src/log_level.cpp
    src/local_time.cpp
    src/logging.cpp
    src/loopback_socket.cpp
    src/mcp_lines.cpp
    src/mcp_protocol.cpp
    src/mcp_socket.cpp
    src/mcp_stdio.cpp
    src/platform.cpp
    src/platform_cursor.cpp
    src/platform_desktop.cpp
    src/game_cursor.cpp
    src/platform_file_dialogs.cpp
    src/platform_process.cpp
    ${ENGINE_CORE_PROCESS_SOURCE}
    src/platform_splash.cpp
    src/platform_synthetic_input.cpp
    src/platform_window_frame.cpp
    src/platform_window_icon.cpp
    ${ENGINE_CORE_PLATFORM_OS_SOURCE}
    ${ENGINE_CORE_SOCKET_SOURCE}
    ${ENGINE_CORE_FRAME_OS_SOURCE}
    src/project_data.cpp
    src/cpu_scope_tally.cpp
    src/profiler.cpp
    src/reflect.cpp
    src/service_locator.cpp
    src/thread_affinity.cpp
    src/touch_input.cpp
    src/vfs.cpp
    src/validation_report.cpp
    PUBLIC_INCLUDE_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_BINARY_DIR}/generated
    PUBLIC_DEPS
    Threads::Threads
    # PRIVATE: SDL is the platform layer's implementation, and nothing that
    # links core may reach its headers through core. A target that needs
    # SDL names it itself -- engine_imgui for the editor's SDL3 backend,
    # and the tests that build native events.
    PRIVATE_DEPS
    ${ENGINE_SDL_TARGET}
    PCH
    src/pch.h
)

# The generated header must exist before anything compiles against it.
add_dependencies(engine_core engine_build_info)

# A module's test hooks (engine_add_test_hooks) are compiled with the tests
# and with nothing else, so the editor and the player a user builds hold
# none. PUBLIC on the module all others are built on, because a class whose
# layout depends on it (core/test_counter.h) must be the same in each.
if(ENGINE_BUILD_TESTS)
    target_compile_definitions(engine_core PUBLIC ENGINE_TEST_HOOKS=1)
endif()

engine_add_test_hooks(engine_core)

# PRIVATE: Winsock is the loopback socket's implementation on Windows, DWM
# and the common controls' window subclassing are the app-drawn frame's
# (platform_frame_windows.cpp), and the configuration manager knows the
# display adapters' drivers (platform_os_windows.cpp).
if(WIN32)
    target_link_libraries(engine_core PRIVATE ws2_32 dwmapi comctl32 cfgmgr32)
endif()

# Precompiled header remains PRIVATE via engine_add_module_library(... PCH ...).

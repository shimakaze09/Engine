# Configures root build build settings for the Engine repository.

cmake_minimum_required(VERSION 3.28)

if(POLICY CMP0174)
    cmake_policy(SET CMP0174 NEW)
endif()
# MSVC's runtime checks come from each target's MSVC_RUNTIME_CHECKS rather
# than the configuration's flags, so a host tool built optimized in a Debug
# build can drop /RTC1, which cl refuses beside /O2.
if(POLICY CMP0184)
    cmake_policy(SET CMP0184 NEW)
    # Fetched projects too: under the old behavior their Debug targets would
    # read /RTC1 from flags that, under the new one, no longer carry it.
    set(CMAKE_POLICY_DEFAULT_CMP0184 NEW)
endif()

# ---- Support-matrix rejection (pre-project) ----
# The cmake_configure_rejects_* probes each spawn a fresh configure and
# assert fast failure. Rejecting BEFORE project() keeps every rejection
# free of compiler detection — which dominates a fresh configure on
# Windows and pushed the probes past their timeout on loaded CI runners.
# Host identity uses CMAKE_HOST_* because WIN32/APPLE only exist after
# project().
if(CMAKE_HOST_WIN32)
    set(_ENGINE_HOST_PLATFORM "Win64")
elseif(CMAKE_HOST_APPLE)
    set(_ENGINE_HOST_PLATFORM "macOS")
else()
    set(_ENGINE_HOST_PLATFORM "Linux")
endif()

if(DEFINED ENGINE_TARGET_PLATFORM)
    set(_ENGINE_EARLY_TARGET "${ENGINE_TARGET_PLATFORM}")
else()
    set(_ENGINE_EARLY_TARGET "${_ENGINE_HOST_PLATFORM}")
endif()

set(_ENGINE_VALID_PLATFORMS Win64 Linux macOS Android iOS Web)
if(NOT _ENGINE_EARLY_TARGET IN_LIST _ENGINE_VALID_PLATFORMS)
    message(FATAL_ERROR "ENGINE_TARGET_PLATFORM='${_ENGINE_EARLY_TARGET}' is not valid. "
        "Choose one of: Win64 Linux macOS Android iOS Web")
endif()

set(_ENGINE_UNIMPLEMENTED_PLATFORMS Android iOS)
if(_ENGINE_EARLY_TARGET IN_LIST _ENGINE_UNIMPLEMENTED_PLATFORMS)
    message(FATAL_ERROR
        "ENGINE_TARGET_PLATFORM='${_ENGINE_EARLY_TARGET}' has no toolchain, "
        "renderer backend, or dependency graph in this repo yet. "
        "Configuring for it would pass this check and then fail "
        "later during dependency discovery, compilation, or linking instead "
        "of here with a clear reason. Supported targets today: Win64, "
        "Linux, macOS (build + headless-test lane), Web (Emscripten).")
endif()

# Web without any toolchain file cannot be an emcmake configure; reject
# before compiler detection. The authoritative EMSCRIPTEN check still
# runs post-project once the supplied toolchain has been processed.
if(_ENGINE_EARLY_TARGET STREQUAL "Web" AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    message(FATAL_ERROR
        "ENGINE_TARGET_PLATFORM=Web requires the Emscripten toolchain: "
        "configure through 'emcmake cmake ...' (emsdk).")
endif()

# A desktop target that does not match the host, with no toolchain file
# supplied, is always a host/target mistake in this natively-built-only
# repo. Web is exempt here — its gates are above and post-project.
if(NOT _ENGINE_EARLY_TARGET STREQUAL "Web"
   AND NOT DEFINED CMAKE_TOOLCHAIN_FILE
   AND NOT _ENGINE_EARLY_TARGET STREQUAL _ENGINE_HOST_PLATFORM)
    message(FATAL_ERROR
        "ENGINE_TARGET_PLATFORM='${_ENGINE_EARLY_TARGET}' does not match "
        "the host platform ('${_ENGINE_HOST_PLATFORM}'), and no "
        "cross-compilation toolchain (CMAKE_TOOLCHAIN_FILE) was supplied. "
        "This repo builds natively only today, so an unmatched target "
        "platform is always a host/target mistake, not a supported "
        "cross-compile.")
endif()

project(Engine VERSION 0.1.0 LANGUAGES C CXX)

include(${CMAKE_SOURCE_DIR}/cmake/EngineHelpers.cmake)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# No target uses C++20 modules. CMake 3.28+ would otherwise add a
# dependency-scan and a dyndep step per C++23 translation unit under Ninja,
# a quarter of all build steps on the Windows lanes.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

find_package(Threads REQUIRED)
# ---- Platform target ----
# Valid values: Win64 Linux macOS Android iOS Web
# Default auto-detected from CMake's current host/target when not specified.
#
# Support matrix (target platform x toolchain x renderer backend). A
# mismatched or unimplemented target is rejected here, before dependency
# discovery, compilation or linking can fail on it:
#   Win64  - native only (no cross-compile toolchain is wired up in this
#            repo). Full editor + runtime. Primary lane alongside Linux.
#   Linux  - native only. Full editor + runtime.
#   macOS  - native only. Editor + runtime on Metal (docs/decisions/0015);
#            AppleClang 16 (Xcode 16) or newer builds shaderc and cooks the
#            metal profile. CI runs Metal regressions on the runner's
#            paravirtual GPU; the live editor rests on a human observation.
#   Web    - Emscripten runtime build; see below.
#   Android, iOS - no toolchain or dependency graph exists for these yet.
#            Configure fails fast below.
#
# Validation, unimplemented-platform, no-toolchain-Web, and host-mismatch
# rejection all run in the pre-project block above so a rejected
# configure never pays compiler detection; this section only publishes
# the cache variable for accepted targets.
if(NOT DEFINED ENGINE_TARGET_PLATFORM)
    set(ENGINE_TARGET_PLATFORM "${_ENGINE_HOST_PLATFORM}" CACHE STRING "Target platform for the engine build")
else()
    set(ENGINE_TARGET_PLATFORM "${ENGINE_TARGET_PLATFORM}" CACHE STRING "Target platform for the engine build")
endif()

set_property(CACHE ENGINE_TARGET_PLATFORM PROPERTY STRINGS Win64 Linux macOS Android iOS Web)

# Web: requires the Emscripten toolchain (emcmake) and the bgfx
# backend — the runtime ships as wasm with the share-ready HTML shell;
# tests/tools stay host-side.
if(ENGINE_TARGET_PLATFORM STREQUAL "Web")
    if(NOT EMSCRIPTEN)
        message(FATAL_ERROR
            "ENGINE_TARGET_PLATFORM=Web requires the Emscripten toolchain: "
            "configure through 'emcmake cmake ...' (emsdk).")
    endif()
    # wasm SIMD: bx compiles with -msse4.2 (Emscripten emulates the
    # intrinsics but requires the companion flag), and the engine's own
    # SSE2 math paths ride the same emulation.
    add_compile_options(-msimd128)
    # Threads for the job system (hosting needs COOP/COEP headers for
    # SharedArrayBuffer), growable memory, and a strict WebGL2 context
    # for bgfx.
    add_compile_options(-pthread)
    # Every engine thread comes from the page's prewarmed worker pool. A
    # thread past it starts only once the main thread returns to the
    # browser, so a join or a wait on one before then hangs the page; the
    # strict pool refuses that spawn instead. The job system takes what
    # asset streaming's four workers leave (checked in asset_streaming.cpp).
    set(ENGINE_WEB_PTHREAD_POOL_SIZE 8)
    set(ENGINE_WEB_JOB_WORKERS 4)
    add_compile_definitions(
        ENGINE_WEB_PTHREAD_POOL_SIZE=${ENGINE_WEB_PTHREAD_POOL_SIZE}
        ENGINE_WEB_JOB_WORKERS=${ENGINE_WEB_JOB_WORKERS})
    add_link_options(-pthread
        "-sPTHREAD_POOL_SIZE=${ENGINE_WEB_PTHREAD_POOL_SIZE}"
        "-sPTHREAD_POOL_SIZE_STRICT=2"
        "-sALLOW_MEMORY_GROWTH=1" "-sINITIAL_MEMORY=268435456"
        "-sMIN_WEBGL_VERSION=2" "-sMAX_WEBGL_VERSION=2"
        "-sSTACK_SIZE=1048576")
    # The runtime exports every page needs, in one place because emcc
    # keeps only the last -sEXPORTED_RUNTIME_METHODS it sees. ENV is how a
    # shell seeds ENGINE_CVAR_* before main runs; HEAPF32 is how
    # miniaudio's WebAudio callback reaches the mix buffer (without it
    # every audio callback throws on Module.HEAPF32 being undefined).
    add_link_options("-sEXPORTED_RUNTIME_METHODS=ENV,HEAPF32")
    # Saves live on an IndexedDB-backed mount the page reads in before
    # main() runs (core/web/persistent_storage.js), so they outlive the
    # page; the platform layer points its save base there.
    add_link_options(-lidbfs.js
        "SHELL:--pre-js ${CMAKE_SOURCE_DIR}/core/web/persistent_storage.js")
endif()

if(NOT CMAKE_CROSSCOMPILING AND NOT ENGINE_TARGET_PLATFORM STREQUAL _ENGINE_HOST_PLATFORM)
    message(FATAL_ERROR
        "ENGINE_TARGET_PLATFORM='${ENGINE_TARGET_PLATFORM}' does not match "
        "the platform CMake is actually configuring for ('${_ENGINE_HOST_PLATFORM}'), "
        "and no cross-compilation toolchain (CMAKE_TOOLCHAIN_FILE / "
        "CMAKE_SYSTEM_NAME) was supplied. This repo builds natively only "
        "today, so an unmatched target platform is always a host/target "
        "mistake, not a supported cross-compile — it would otherwise apply "
        "the wrong ENGINE_PLATFORM_* compile definitions to a native build "
        "instead of failing here.")
endif()

message(STATUS "ENGINE_TARGET_PLATFORM: ${ENGINE_TARGET_PLATFORM}")

# ---- Sanitizer lane (ASAN + UBSAN; GCC/Clang only) ----
# Enable with: cmake -S . -B build -DENGINE_SANITIZERS=ON
# Declared before the first FetchContent_MakeAvailable so the
# instrumentation reaches bgfx and SDL3 too: add_compile_options applies
# only to targets created after the call, and a fetched dependency
# snapshots the directory's options when its subdirectory is added.
option(ENGINE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(ENGINE_SANITIZERS)
    if(MSVC)
        message(WARNING "ENGINE_SANITIZERS is not supported with MSVC; option ignored.")
    else()
        # vptr needs RTTI on both sides of a virtual call. The engine builds
        # without RTTI, so the check misreports engine objects handed to
        # third-party interfaces (bgfx::CallbackI) now that these flags reach
        # the third-party targets; it cannot verify anything here.
        add_compile_options(-fsanitize=address,undefined -fno-sanitize=vptr
                            -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address,undefined -fno-sanitize=vptr)
        message(STATUS "ENGINE_SANITIZERS: ASAN + UBSAN enabled")
    endif()
endif()

# The sample game is a project of its own (samples/island: island.project
# and its assets/), copied whole into the build tree, where the editor
# opens it when started without a project path.
set(ENGINE_SAMPLE_PROJECT_SOURCE_DIR "${CMAKE_SOURCE_DIR}/samples/island" CACHE PATH
    "The bundled sample project")
set(ENGINE_SAMPLE_PROJECT_OUTPUT_DIR "${CMAKE_BINARY_DIR}/samples/island" CACHE PATH
    "Build-tree copy of the bundled sample project")
# The engine's own content (shaders, fonts, web shell, bootstrap mesh),
# kept apart from the game's and mounted at engine/ (EngineConfig::engineRoot).
set(ENGINE_ENGINE_ASSET_SOURCE_DIR "${CMAKE_SOURCE_DIR}/engine_assets" CACHE PATH
    "Engine content directory synced for local editor/runtime builds")
set(ENGINE_ENGINE_ASSET_OUTPUT_DIR "${CMAKE_BINARY_DIR}/engine_assets" CACHE PATH
    "Build-tree engine content directory, holding the cooked shaders")

# The render backend option. bgfx is the engine's only render backend
# (docs/decisions/0001). The cache variable survives so existing -D
# invocations keep working; any value other than bgfx is rejected.
set(ENGINE_RENDERER_BACKEND "bgfx" CACHE STRING
    "Render backend: bgfx (the only backend)")
set_property(CACHE ENGINE_RENDERER_BACKEND PROPERTY STRINGS bgfx)
if(NOT ENGINE_RENDERER_BACKEND STREQUAL "bgfx")
    message(FATAL_ERROR
        "ENGINE_RENDERER_BACKEND must be 'bgfx' (the only backend); "
        "got '${ENGINE_RENDERER_BACKEND}'")
endif()

# bgfx dependency (bx/bimg via the bgfx.cmake superproject).
include(FetchContent)
    # 16 sampler stages (PUBLIC define, forwarded by the superproject),
    # pinned explicitly because raising it is a trap: bgfx's D3D11
    # backend passes this count VERBATIM to VS/PS/CSSetSamplers, whose
    # slot table is hard-capped at 16 — the former 32 overran the
    # driver's table and crashed (silent 0xC0000005) on the first D3D11
    # frame (Vulkan clamps, D3D12 never uses it as an API count). The
    # engine's unit map fits: it tops out at register 15.
    set(BGFX_CONFIG_MAX_TEXTURE_SAMPLERS 16 CACHE STRING
        "bgfx sampler stages (D3D11 SetSamplers hard cap; unit map tops at 15)"
        FORCE)
    # Two shaders for every program the renderer may hold
    # (renderer/src/program_capacity.h, kMaxDeviceShaders), so no program
    # the published shading-program limit admits fails at createShader.
    set(BGFX_CONFIG_MAX_SHADERS 1024 CACHE STRING
        "bgfx shader count (two per program; program_capacity.h)" FORCE)
    # Two frame buffers for every render target the device may hold
    # (renderer/src/render_device_bgfx_context.h, kMaxDeviceTargets): bgfx
    # keeps a destroyed one until the frame ends, so a frame that makes
    # its targets anew, as a resize does, needs the old and the new.
    set(BGFX_CONFIG_MAX_FRAME_BUFFERS 512 CACHE STRING
        "bgfx frame buffer count (two per render target)" FORCE)
    # The markers a graphics debugger groups a capture by: with them it reads
    # as the engine's named passes in a release build too, not only a debug
    # one. They cost a call or two a pass, which goes nowhere without a
    # debugger listening.
    set(BGFX_CONFIG_DEBUG_ANNOTATION ON CACHE BOOL
        "bgfx pass names in graphics debuggers, in every configuration" FORCE)
    # shaderc's toolchain (glslang/spirv-*) dominates a cold bgfx build;
    # lanes that never consume cooked binaries (sanitizers, analysis,
    # benchmarks) turn it off — the cooked test sections skip
    # gracefully when no cook target exists.
    option(ENGINE_BGFX_SHADERC
        "Build bgfx shaderc and cook the shader manifest" ON)
    if((ENGINE_TARGET_PLATFORM STREQUAL "macOS") AND ENGINE_BGFX_SHADERC AND
       (CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang") AND
       (CMAKE_CXX_COMPILER_VERSION VERSION_LESS 16))
        message(FATAL_ERROR
            "shaderc needs AppleClang 16 (Xcode 16) or newer: its tint "
            "uses class template argument deduction for aggregates. "
            "Install Xcode 16, or configure with -DENGINE_BGFX_SHADERC=OFF "
            "for a build that cannot cook shaders.")
    endif()
    # shaderc is a host tool; wasm builds consume host-cooked binaries.
    if(EMSCRIPTEN)
        set(BGFX_BUILD_TOOLS OFF CACHE BOOL "bgfx shaderc/tools" FORCE)
        # bgfx defaults browser GL contexts to ES 2.0 (WebGL1); the cooked
        # essl shaders are 300_es, so require a WebGL2 context.
        set(BGFX_OPENGLES_VERSION 30 CACHE STRING
            "bgfx minimum GLES context version (WebGL2)" FORCE)
    elseif(NOT ENGINE_BGFX_SHADERC)
        set(BGFX_BUILD_TOOLS OFF CACHE BOOL "bgfx shaderc/tools" FORCE)
    else()
        set(BGFX_BUILD_TOOLS ON CACHE BOOL "bgfx shaderc/tools" FORCE)
    endif()
    set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "bgfx examples" FORCE)
    set(BGFX_INSTALL OFF CACHE BOOL "bgfx install rules" FORCE)
    set(BGFX_AMALGAMATED OFF CACHE BOOL "bgfx amalgamated build" FORCE)
    FetchContent_Declare(
        bgfx
        GIT_REPOSITORY https://github.com/bkaradzic/bgfx.cmake.git
        GIT_TAG 12428216cfa33eb34dc91187ad3a3c92196c9849 # v1.153.9398-566
    )
    engine_make_third_party_available(bgfx)
    # The engine's local bgfx fixes, applied before bgfx compiles
    # (decision 0022).
    include(${CMAKE_SOURCE_DIR}/cmake/patch_bgfx.cmake)
    engine_patch_bgfx("${bgfx_SOURCE_DIR}")
    if(NOT TARGET bgfx)
        message(FATAL_ERROR "bgfx backend requested but the bgfx target was "
                            "not created by the fetched superproject.")
    endif()
    engine_optimize_host_tool(shaderc fcpp glsl-optimizer glslang
                              spirv-cross spirv-opt tint)
    # The editor cooks a project's own surfaces through the packer, with
    # the shader compiler and the bgfx headers a shader includes that it
    # finds in shader_tools/ beside the packer
    # (editor/src/editor_asset_packer.h). They get a folder of their own
    # because shaderc's build copies its DXC library beside it, and Windows
    # searches the editor's folder first for every library the editor loads.
    if(TARGET shaderc)
        set_target_properties(shaderc PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/shader_tools")
        foreach(_engine_shader_header IN ITEMS bgfx_shader.sh bgfx_compute.sh)
            configure_file(
                "${bgfx_SOURCE_DIR}/bgfx/src/${_engine_shader_header}"
                "${CMAKE_BINARY_DIR}/shader_tools/${_engine_shader_header}"
                COPYONLY)
        endforeach()
    endif()
    # The texture ENCODER uses real x86 intrinsics and only texturec (a
    # host tool) links it; keep it out of wasm builds.
    if(EMSCRIPTEN AND TARGET bimg_encode)
        set_target_properties(bimg_encode PROPERTIES EXCLUDE_FROM_ALL TRUE)
    endif()

find_package(SDL3 CONFIG QUIET)
if(NOT SDL3_FOUND)
    include(FetchContent)
    set(SDL_SHARED OFF CACHE BOOL "Build SDL shared library" FORCE)
    set(SDL_STATIC ON CACHE BOOL "Build SDL static library" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "Build SDL test library" FORCE)
    FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG f87239e71e42da91ca317a12eefb82cfbf3393eb # release-3.4.12
    )
    engine_make_third_party_available(SDL3)
endif()

if(NOT SDL3_FOUND AND NOT TARGET SDL3::SDL3-static AND NOT TARGET SDL3::SDL3)
    message(FATAL_ERROR "SDL3 is required but was not found or fetched.")
endif()

if(TARGET SDL3::SDL3-static)
    set(ENGINE_SDL_TARGET SDL3::SDL3-static)
elseif(TARGET SDL3::SDL3)
    set(ENGINE_SDL_TARGET SDL3::SDL3)
else()
    message(FATAL_ERROR "No SDL3 CMake target is available.")
endif()

if(APPLE)
    foreach(_engine_sdl_target SDL3-static SDL3-shared)
        if(TARGET ${_engine_sdl_target})
            target_compile_options(${_engine_sdl_target} PRIVATE -Wno-deprecated-declarations)
        endif()
    endforeach()
    unset(_engine_sdl_target)

    # Silence OpenGL and third-party dependency deprecation noise on macOS.
    add_compile_definitions(GL_SILENCE_DEPRECATION)
    add_link_options(-Wl,-no_warn_duplicate_libraries)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(ENGINE_MAX_ENTITIES "65536" CACHE STRING "Maximum runtime world entities (compile-time constant)")

if(NOT ENGINE_MAX_ENTITIES MATCHES "^[0-9]+$" OR
   ENGINE_MAX_ENTITIES LESS 1)
    message(FATAL_ERROR "ENGINE_MAX_ENTITIES must be a positive integer, got '${ENGINE_MAX_ENTITIES}'")
endif()

add_compile_definitions(ENGINE_MAX_ENTITIES=${ENGINE_MAX_ENTITIES})

# Strict floating point is the simulation's contract, so it covers the
# engine and the Lua VM that game scripts run on, which are declared after
# this point. bgfx and SDL3 are fetched above it on purpose: neither feeds
# the simulation, and MSVC's C front end rejects SDL's static float
# initializers under /fp:strict.
option(ENGINE_DETERMINISTIC_FLOATS "Enable strict floating-point determinism flags" ON)
if(ENGINE_DETERMINISTIC_FLOATS)
    if(MSVC)
        add_compile_options(/fp:strict)
    else()
        add_compile_options(-ffp-contract=off -fno-fast-math)
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            add_compile_options(-fexcess-precision=standard)
        endif()
    endif()
    message(STATUS "ENGINE_DETERMINISTIC_FLOATS: strict floating-point flags enabled")
endif()

if(MSVC)
    foreach(_engine_flag_var
            CMAKE_CXX_FLAGS
            CMAKE_CXX_FLAGS_DEBUG
            CMAKE_CXX_FLAGS_RELEASE
            CMAKE_CXX_FLAGS_RELWITHDEBINFO
            CMAKE_CXX_FLAGS_MINSIZEREL)
        if(DEFINED ${_engine_flag_var})
            string(REGEX REPLACE "[/-]EH[a-zA-Z0-9-]*" ""
                _engine_cleaned_flags "${${_engine_flag_var}}")
            set(${_engine_flag_var} "${_engine_cleaned_flags}" CACHE STRING
                "CXX flags with default exception mode removed" FORCE)
        endif()
    endforeach()
    add_compile_definitions(_HAS_EXCEPTIONS=0)
endif()

# Warning/conformance flags are per-target: engine_apply_strict_compile_options
# in cmake/EngineHelpers.cmake, applied by the module/executable helpers so
# third-party FetchContent targets never inherit them.

# Tests are for engine contributors: a user building the engine gets the
# editor, runtime and tools only, as SDL3's SDL_TESTS and Godot's tests=no
# default. The -dev and -bench presets and CI turn them on.
option(ENGINE_BUILD_TESTS "Build the engine's test suites (contributors)" OFF)
option(ENGINE_BUILD_TOOLS "Build engine tools" ON)

# ---- Per-platform compile definitions ----
if(ENGINE_TARGET_PLATFORM STREQUAL "Win64")
    add_compile_definitions(ENGINE_PLATFORM_WIN64=1)
elseif(ENGINE_TARGET_PLATFORM STREQUAL "Linux")
    add_compile_definitions(ENGINE_PLATFORM_LINUX=1)
elseif(ENGINE_TARGET_PLATFORM STREQUAL "macOS")
    add_compile_definitions(ENGINE_PLATFORM_MACOS=1)
elseif(ENGINE_TARGET_PLATFORM STREQUAL "Android")
    add_compile_definitions(ENGINE_PLATFORM_ANDROID=1)
elseif(ENGINE_TARGET_PLATFORM STREQUAL "iOS")
    add_compile_definitions(ENGINE_PLATFORM_IOS=1)
elseif(ENGINE_TARGET_PLATFORM STREQUAL "Web")
    add_compile_definitions(ENGINE_PLATFORM_WEB=1)
endif()


# ---- Static analysis target (cppcheck) ----
# Run with: cmake --build build --target analysis
# ---- P1-M1-A3: Incremental compilation audit results ----
# A3a (include audit): 0 public headers leak SDL/GL/Lua/ImGui types. All
#      engine module boundaries are clean. The heaviest public headers are
#      world.h (10 includes) and render_prep_pipeline.h (8 includes); all
#      includes justified by types used. No unnecessary transitive includes.
# A3b (#pragma once audit): 54/54 engine headers use #pragma once.
#      Zero #ifndef include guards found.
# A3c (rebuild timing): Touching core/include/engine/core/logging.h triggers
#      34 TUs to recompile in ~36s (MSVC, Debug, Win64, 2025-04-11).
#      logging.h is in the core PCH — touching it invalidates the PCH, which
#      is expected behaviour. Non-PCH headers like sparse_set.h or math types
#      would trigger fewer TUs.

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_custom_target(source_comment_audit
        COMMAND ${Python3_EXECUTABLE}
        "${CMAKE_SOURCE_DIR}/tools/check_source_comments.py"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMENT "Checking source file-level comments"
        VERBATIM
    )
endif()

option(ENGINE_REQUIRE_ANALYSIS_TOOL
    "Require cppcheck or clang-tidy and create a failing analysis target when neither is found"
    OFF
)
find_program(CPPCHECK_EXE NAMES cppcheck DOC "Path to cppcheck")
find_program(CLANG_TIDY_EXE NAMES clang-tidy DOC "Path to clang-tidy")
if(CPPCHECK_EXE)
    add_custom_target(analysis
        COMMAND ${CPPCHECK_EXE}
        --project=${CMAKE_BINARY_DIR}/compile_commands.json
        --enable=warning,performance,portability
        --std=c++20
        --error-exitcode=1
        --suppress=missingIncludeSystem
        --suppress=unmatchedSuppression
        --suppress=preprocessorErrorDirective
        --suppress=*:*_deps/*
        --suppress=arithOperationsOnVoidPointer:*/core/src/json.cpp
        --suppress=duplInheritedMember:*/runtime/include/engine/runtime/world.h
        --suppress=duplInheritedMember:*/runtime/src/world.cpp
        # False positive: create_program is an opaque function pointer, so
        # cppcheck assumes the returned DeviceProgramHandle (a plain
        # uint32) captures the variant source buffers passed to it.
        --suppress=returnDanglingLifetime:*/renderer/src/shader_system.cpp
        # Intentional: PhysicsContext::operator= leaves collisionDispatch
        # untouched because the dispatch is run-tier state the engine
        # installs on the live World, not world content a scene commit may
        # overwrite (the rationale lives beside the definition).
        --suppress=operatorEqVarError:*/physics/src/physics_payloads.cpp
        -i "${CMAKE_BINARY_DIR}/_deps"
        -i "${CMAKE_SOURCE_DIR}/tests"
        -i "${CMAKE_SOURCE_DIR}/tools"
        COMMENT "Running cppcheck static analysis"
        VERBATIM
    )
    message(STATUS "Static analysis target 'analysis' configured (cppcheck: ${CPPCHECK_EXE})")
elseif(CLANG_TIDY_EXE AND Python3_Interpreter_FOUND)
    add_custom_target(analysis
        COMMAND ${Python3_EXECUTABLE}
        "${CMAKE_SOURCE_DIR}/tools/run_clang_tidy_analysis.py"
        "${CMAKE_BINARY_DIR}/compile_commands.json"
        "${CLANG_TIDY_EXE}"
        "${CMAKE_BINARY_DIR}"
        COMMENT "Running clang-tidy static analysis"
        VERBATIM
    )
    message(STATUS "Static analysis target 'analysis' configured (clang-tidy: ${CLANG_TIDY_EXE})")
elseif(ENGINE_REQUIRE_ANALYSIS_TOOL)
    add_custom_target(analysis
        COMMAND ${CMAKE_COMMAND} -E echo
        "No static analyzer found. Install cppcheck or clang-tidy."
        COMMAND ${CMAKE_COMMAND} -E false
        COMMENT "Static analysis target unavailable"
    )
    message(WARNING "No static analyzer found; 'analysis' target will fail.")
else()
    message(STATUS "Static analysis target 'analysis' not configured; install cppcheck or clang-tidy, or set ENGINE_REQUIRE_ANALYSIS_TOOL=ON to require one.")
endif()

include(FetchContent)
FetchContent_Declare(
    lua
    GIT_REPOSITORY https://github.com/lua/lua.git
    GIT_TAG 6443185167c77adcc8552a3fee7edab7895db1a9 # v5.4.6
)
FetchContent_MakeAvailable(lua)
# The engine's read-only tables, applied before Lua compiles (decision
# 0029).
include(${CMAKE_SOURCE_DIR}/cmake/patch_lua.cmake)
engine_patch_lua("${lua_SOURCE_DIR}")

set(ENGINE_LUA_SOURCE_DIR ${lua_SOURCE_DIR})
add_library(engine_lua STATIC
    ${ENGINE_LUA_SOURCE_DIR}/lapi.c
    ${ENGINE_LUA_SOURCE_DIR}/lauxlib.c
    ${ENGINE_LUA_SOURCE_DIR}/lbaselib.c
    ${ENGINE_LUA_SOURCE_DIR}/lcode.c
    ${ENGINE_LUA_SOURCE_DIR}/lcorolib.c
    ${ENGINE_LUA_SOURCE_DIR}/lctype.c
    ${ENGINE_LUA_SOURCE_DIR}/ldblib.c
    ${ENGINE_LUA_SOURCE_DIR}/ldebug.c
    ${ENGINE_LUA_SOURCE_DIR}/ldo.c
    ${ENGINE_LUA_SOURCE_DIR}/ldump.c
    ${ENGINE_LUA_SOURCE_DIR}/lfunc.c
    ${ENGINE_LUA_SOURCE_DIR}/lgc.c
    ${ENGINE_LUA_SOURCE_DIR}/linit.c
    ${ENGINE_LUA_SOURCE_DIR}/liolib.c
    ${ENGINE_LUA_SOURCE_DIR}/llex.c
    ${ENGINE_LUA_SOURCE_DIR}/lmathlib.c
    ${ENGINE_LUA_SOURCE_DIR}/lmem.c
    ${ENGINE_LUA_SOURCE_DIR}/loadlib.c
    ${ENGINE_LUA_SOURCE_DIR}/lobject.c
    ${ENGINE_LUA_SOURCE_DIR}/lopcodes.c
    ${ENGINE_LUA_SOURCE_DIR}/loslib.c
    ${ENGINE_LUA_SOURCE_DIR}/lparser.c
    ${ENGINE_LUA_SOURCE_DIR}/lstate.c
    ${ENGINE_LUA_SOURCE_DIR}/lstring.c
    ${ENGINE_LUA_SOURCE_DIR}/lstrlib.c
    ${ENGINE_LUA_SOURCE_DIR}/ltable.c
    ${ENGINE_LUA_SOURCE_DIR}/ltablib.c
    ${ENGINE_LUA_SOURCE_DIR}/ltm.c
    ${ENGINE_LUA_SOURCE_DIR}/lundump.c
    ${ENGINE_LUA_SOURCE_DIR}/lutf8lib.c
    ${ENGINE_LUA_SOURCE_DIR}/lvm.c
    ${ENGINE_LUA_SOURCE_DIR}/lzio.c
)

target_include_directories(engine_lua PUBLIC ${ENGINE_LUA_SOURCE_DIR})

if(WIN32)
    target_compile_definitions(engine_lua PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

if(MSVC)
    target_compile_options(engine_lua PRIVATE /W0 /WX-)
else()
    target_compile_options(engine_lua PRIVATE -w -Wno-error)
endif()

# Lua's string-hash seed is pinned so table iteration over string keys is
# the same in every process. It is a function-like macro, which MSVC
# cannot define on the command line, so the definition is force-included
# instead: /FI and -include are the same mechanism on all three lanes.
set(_ENGINE_LUA_SEED_HEADER
    "${CMAKE_SOURCE_DIR}/scripting/src/lua_seed_override.h")
if(MSVC)
    target_compile_options(engine_lua PRIVATE
        "/FI${_ENGINE_LUA_SEED_HEADER}")
else()
    target_compile_options(engine_lua PRIVATE
        "-include" "${_ENGINE_LUA_SEED_HEADER}")
endif()

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG 329c5a6b3be75ebf54506d3ae94b836ffcf19fa0 # docking branch snapshot
)
FetchContent_MakeAvailable(imgui)

FetchContent_Declare(
    imguizmo
    GIT_REPOSITORY https://github.com/CedricGuillemet/ImGuizmo.git
    GIT_TAG a15acd87a3f3241a29ea1363ceafc680dca3a96b # master snapshot
)
FetchContent_MakeAvailable(imguizmo)

add_library(engine_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imguizmo_SOURCE_DIR}/ImGuizmo.cpp
)

target_include_directories(engine_imgui
    PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
    ${imguizmo_SOURCE_DIR}
)

target_compile_features(engine_imgui PUBLIC cxx_std_23)

target_link_libraries(engine_imgui
    PUBLIC
    ${ENGINE_SDL_TARGET}
)

if(MSVC)
    target_compile_options(engine_imgui PRIVATE /W0 /WX-)
else()
    target_compile_options(engine_imgui PRIVATE -w -Wno-error)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|i[3-6]86")
    target_compile_definitions(engine_imgui PRIVATE __PRFCHWINTRIN_H)
endif()

if(ENGINE_BUILD_TOOLS)
    FetchContent_Declare(
        cgltf
        GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
        GIT_TAG 52c23814dbb60c2fbb54750ddf41d342d432a498 # v1.14
    )
    FetchContent_MakeAvailable(cgltf)
    set(ENGINE_CGLTF_INCLUDE_DIR ${cgltf_SOURCE_DIR})
endif()

FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 31c1ad37456438565541f4919958214b6e762fb4 # master snapshot
)
FetchContent_MakeAvailable(stb)
set(ENGINE_STB_INCLUDE_DIR ${stb_SOURCE_DIR})

if(EXISTS "${ENGINE_SAMPLE_PROJECT_SOURCE_DIR}")
    add_custom_target(copy_sample_project ALL
        COMMAND ${CMAKE_COMMAND}
        "-DSOURCE_DIR=${ENGINE_SAMPLE_PROJECT_SOURCE_DIR}"
        "-DDEST_DIR=${ENGINE_SAMPLE_PROJECT_OUTPUT_DIR}"
        "-DMANIFEST=${CMAKE_BINARY_DIR}/sample_project.synced"
        -P "${CMAKE_SOURCE_DIR}/cmake/sync_tree.cmake"
        COMMENT "Syncing the sample project to the build directory"
    )
endif()
if(EXISTS "${ENGINE_ENGINE_ASSET_SOURCE_DIR}")
    add_custom_target(copy_engine_assets ALL
        COMMAND ${CMAKE_COMMAND}
        "-DSOURCE_DIR=${ENGINE_ENGINE_ASSET_SOURCE_DIR}"
        "-DDEST_DIR=${ENGINE_ENGINE_ASSET_OUTPUT_DIR}"
        "-DMANIFEST=${CMAKE_BINARY_DIR}/engine_assets.synced"
        -P "${CMAKE_SOURCE_DIR}/cmake/sync_tree.cmake"
        COMMENT "Syncing engine content to build directory"
    )
endif()

# Web pages ship the synced asset and engine content trees preloaded into
# the wasm FS, with cooked bgfx shader binaries from a host cook: shaderc
# cannot build under Emscripten, so ENGINE_WEB_COOKED_DIR names a native
# build's cooked output (<native-build>/engine_assets/shaders/bgfx/cooked),
# copied into the packaged engine content tree before every link. The .data archive only regenerates at link,
# so the copy stamp is a link dependency of every page
# (engine_package_web_page) and a recook repackages instead of silently
# shipping stale binaries.
if(ENGINE_TARGET_PLATFORM STREQUAL "Web")
    set(ENGINE_WEB_COOKED_DIR "" CACHE PATH
        "Host-cooked bgfx shader dir packaged into the web build")
    if(ENGINE_WEB_COOKED_DIR STREQUAL "")
        message(FATAL_ERROR
            "ENGINE_TARGET_PLATFORM=Web needs ENGINE_WEB_COOKED_DIR: the "
            "path to a native build's cooked shaders "
            "(<native-build>/engine_assets/shaders/bgfx/cooked); shaderc cannot "
            "build under Emscripten, so the web package consumes a host "
            "cook.")
    endif()
    set(ENGINE_WEB_COOK_STAMP "${CMAKE_BINARY_DIR}/web_cooked_shaders.stamp")
    add_custom_command(
        OUTPUT "${ENGINE_WEB_COOK_STAMP}"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${ENGINE_WEB_COOKED_DIR}"
            "${ENGINE_ENGINE_ASSET_OUTPUT_DIR}/shaders/bgfx/cooked"
        COMMAND ${CMAKE_COMMAND} -E touch "${ENGINE_WEB_COOK_STAMP}"
        DEPENDS "${ENGINE_WEB_COOKED_DIR}/bgfx_shaders.cookstamp"
        COMMENT "Packaging host-cooked bgfx shaders into the web assets")
    add_custom_target(web_cooked_shaders DEPENDS "${ENGINE_WEB_COOK_STAMP}")
endif()

add_subdirectory(core)
add_subdirectory(math)
add_subdirectory(content)
add_subdirectory(physics)
add_subdirectory(navigation)
add_subdirectory(scripting)
add_subdirectory(renderer)
add_subdirectory(audio)
add_subdirectory(runtime)
add_subdirectory(editor)
# Ahead of the applications, which carry the icon it writes. Whatever
# ENGINE_BUILD_TOOLS says, because it is a step of their own build.
if(NOT (ENGINE_TARGET_PLATFORM STREQUAL "Web"))
    add_subdirectory(tools/app_icon)
endif()
add_subdirectory(app)
add_subdirectory(player)

if(ENGINE_BUILD_TOOLS)
    add_subdirectory(tools)
endif()

# bgfx shader cook: when the bgfx backend and tools are
# both built, the packer cooks the manifest's shader variants per
# profile into the build-tree engine content dir with shaderc from the
# fetched superproject; the cook stamp keeps incremental builds a no-op.
if(ENGINE_BUILD_TOOLS AND ENGINE_BGFX_SHADERC AND TARGET copy_engine_assets)
    # Metal cooks on every host (glslang then SPIRV-Cross, no Apple tools),
    # so the lanes that cook prove it. DXIL (Direct3D 12) needs DXC, which
    # shaderc ships for Windows and Linux hosts only. Win64 also cooks DXBC
    # (dx11) — the shadow-array unit map fits its 16-sampler cap and
    # shaderc's DXBC backend needs a Windows host.
    set(_ENGINE_SHADER_PROFILES "glsl,essl,spirv,metal")
    if(ENGINE_TARGET_PLATFORM STREQUAL "Win64")
        set(_ENGINE_SHADER_PROFILES "glsl,essl,spirv,metal,dx11,dxil")
    elseif(ENGINE_TARGET_PLATFORM STREQUAL "Linux")
        set(_ENGINE_SHADER_PROFILES "glsl,essl,spirv,metal,dxil")
    endif()
    add_custom_target(bgfx_shader_cook ALL
        COMMAND $<TARGET_FILE:asset_packer>
            --shader-manifest
            "${ENGINE_ENGINE_ASSET_SOURCE_DIR}/shaders/bgfx/shaders.manifest"
            --shader-out "${ENGINE_ENGINE_ASSET_OUTPUT_DIR}/shaders/bgfx/cooked"
            --shaderc $<TARGET_FILE:shaderc>
            --shader-include "${bgfx_SOURCE_DIR}/bgfx/src"
            --profiles "${_ENGINE_SHADER_PROFILES}"
        COMMENT "Cooking bgfx shader variants"
    )
    add_dependencies(bgfx_shader_cook asset_packer shaderc copy_engine_assets)
endif()

# The editor and the player load the engine's content, the sample project
# and the cooked shaders from beside themselves at startup. Each depends on
# the targets that put them there, so building one alone (an IDE's run
# button builds only its launch target) still produces everything it loads.
foreach(_engine_app IN ITEMS engine_editor_app engine_player)
    foreach(_engine_content IN ITEMS
            copy_engine_assets copy_sample_project bgfx_shader_cook)
        if(TARGET ${_engine_app} AND TARGET ${_engine_content})
            add_dependencies(${_engine_app} ${_engine_content})
        endif()
    endforeach()
endforeach()
# The editor cooks a source by running the asset packer beside it, which
# compiles a surface with the shader compiler beside itself.
foreach(_engine_tool IN ITEMS asset_packer shaderc)
    if(TARGET engine_editor_app AND TARGET ${_engine_tool})
        add_dependencies(engine_editor_app ${_engine_tool})
    endif()
endforeach()

if(ENGINE_BUILD_TESTS AND (ENGINE_TARGET_PLATFORM STREQUAL "Web"))
    # The host suites stay host-side; a web build carries only the browser
    # tests.
    enable_testing()
    add_subdirectory(tests/web)
elseif(ENGINE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

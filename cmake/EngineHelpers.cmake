# Configures engine helpers build settings for the Engine repository.

include(CMakeParseArguments)
include(FetchContent)

# Embedded in every engine executable on Windows: UTF-8 as the active code
# page, so a UTF-8 path names the same file there as everywhere else.
set(ENGINE_WINDOWS_UTF8_MANIFEST "${CMAKE_CURRENT_LIST_DIR}/windows_utf8.manifest")
# The resources a windowed Windows application carries: its icon and name.
set(ENGINE_WINDOWS_APP_RESOURCES "${CMAKE_CURRENT_LIST_DIR}/windows_app.rc.in")

# Adds a fetched third-party CMake project under the policy defaults its
# code was written for, wherever the project leaves a policy unset. A
# macro, so FetchContent's <name>_SOURCE_DIR and <name>_BINARY_DIR reach
# the caller's scope.
#
# CMP0219 (CMake 4.4): code written before 4.4 doubles the backslashes in
# macro arguments for the old unescaping rule, so it defaults to OLD.
# SDL3's ELF dlopen-notes check depends on it: under NEW its test source
# stops compiling and the notes are silently dropped. A
# CMAKE_POLICY_DEFAULT_CMP0219 the user sets wins.
macro(engine_make_third_party_available name)
    if(NOT DEFINED CMAKE_POLICY_DEFAULT_CMP0219)
        set(CMAKE_POLICY_DEFAULT_CMP0219 OLD)
        set(_ENGINE_DEFAULTED_CMP0219 TRUE)
    endif()
    FetchContent_MakeAvailable(${name})
    if(_ENGINE_DEFAULTED_CMP0219)
        unset(CMAKE_POLICY_DEFAULT_CMP0219)
        unset(_ENGINE_DEFAULTED_CMP0219)
    endif()
endmacro()

# Builds the named host tools, programs the build itself runs, optimized in
# a Debug build too, as LLVM's LLVM_OPTIMIZED_TABLEGEN does for tablegen: a
# Debug shaderc took 190 s to cook the shader manifest. Optimization leaves
# the ABI alone, so they still link the configuration's runtime, and only
# the named targets change; a library they share with the engine keeps its
# flags. cl refuses /RTC1 beside /O2, so under cl the targets' runtime
# checks are cleared, which needs CMP0184 (CMake 4.0); an older CMake
# leaves cl's Debug tools unoptimized.
function(engine_optimize_host_tool)
    if(MSVC)
        set(_optimize /O2 /Ob2)
        set(_clear_checks FALSE)
        if(POLICY CMP0184)
            set(_clear_checks TRUE)
        elseif(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
            return()
        endif()
    else()
        set(_optimize -O2)
        set(_clear_checks FALSE)
    endif()
    foreach(_target IN LISTS ARGN)
        if(NOT TARGET ${_target})
            continue()
        endif()
        target_compile_options(${_target} PRIVATE
            "$<$<CONFIG:Debug>:${_optimize}>")
        if(_clear_checks)
            set_property(TARGET ${_target} PROPERTY MSVC_RUNTIME_CHECKS "")
        endif()
    endforeach()
endfunction()

function(engine_set_cxx23 target visibility)
    target_compile_features(${target} ${visibility} cxx_std_23)
endfunction()

# Applies first-party warning/conformance flags (third-party never inherits; /wd4324 allows intentional alignment padding).
function(engine_apply_strict_compile_options target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX /permissive- /GR- /EHs-c- /wd4324)
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic -Werror -fno-exceptions -fno-rtti)
        # Clang >= 19 pedantically flags __COUNTER__ (the reflection
        # macros' anchor) as a C2y extension; every supported compiler
        # implements it. Version-guarded: older clangs reject unknown
        # warning groups under -Werror.
        if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND
           CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 19)
            target_compile_options(${target} PRIVATE -Wno-c2y-extensions)
        endif()
    endif()
endfunction()

# Names the test_hooks folder beside the calling CMakeLists.txt as the one
# that declares <target>'s hooks, what only the engine's own suites reach of
# the module: a counter, a fault to inject, a look at private state. The
# module's own sources and every test find its headers, no other module
# does, and a build without tests has no such folder at all. A hook's
# definition stands under ENGINE_TEST_HOOKS (core/CMakeLists.txt). SOURCES
# names the files in the folder that become part of <target>, for hooks
# that need the module's private headers but no component's own state.
function(engine_add_test_hooks target)
    cmake_parse_arguments(ENGINE_HOOKS "" "" "SOURCES" ${ARGN})
    if(ENGINE_BUILD_TESTS)
        set(_hooks_dir "${CMAKE_CURRENT_SOURCE_DIR}/test_hooks")
        target_include_directories(${target} PRIVATE "${_hooks_dir}")
        foreach(_source IN LISTS ENGINE_HOOKS_SOURCES)
            target_sources(${target} PRIVATE "${_hooks_dir}/${_source}")
        endforeach()
        set_property(GLOBAL APPEND PROPERTY ENGINE_TEST_HOOK_DIRS
            "${_hooks_dir}")
    endif()
endfunction()

function(engine_add_module_library target)
    set(options)
    set(oneValueArgs PCH)
    set(multiValueArgs SOURCES PUBLIC_INCLUDE_DIRS PRIVATE_INCLUDE_DIRS PUBLIC_DEPS PRIVATE_DEPS)
    cmake_parse_arguments(ENGINE_MOD "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

    if(NOT ENGINE_MOD_SOURCES)
        message(FATAL_ERROR "engine_add_module_library(${target}) requires SOURCES")
    endif()

    add_library(${target} STATIC ${ENGINE_MOD_SOURCES})
    engine_set_cxx23(${target} PUBLIC)
    engine_apply_strict_compile_options(${target})

    if(ENGINE_MOD_PUBLIC_INCLUDE_DIRS)
        target_include_directories(${target} PUBLIC ${ENGINE_MOD_PUBLIC_INCLUDE_DIRS})
    endif()

    if(ENGINE_MOD_PRIVATE_INCLUDE_DIRS)
        target_include_directories(${target} PRIVATE ${ENGINE_MOD_PRIVATE_INCLUDE_DIRS})
    endif()

    if(ENGINE_MOD_PUBLIC_DEPS)
        target_link_libraries(${target} PUBLIC ${ENGINE_MOD_PUBLIC_DEPS})
    endif()

    if(ENGINE_MOD_PRIVATE_DEPS)
        target_link_libraries(${target} PRIVATE ${ENGINE_MOD_PRIVATE_DEPS})
    endif()

    if(ENGINE_MOD_PCH)
        target_precompile_headers(${target} PRIVATE ${ENGINE_MOD_PCH})
    endif()
endfunction()

function(engine_add_header_library target)
    set(options)
    set(oneValueArgs)
    set(multiValueArgs PUBLIC_INCLUDE_DIRS PUBLIC_DEPS)
    cmake_parse_arguments(ENGINE_HDR "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

    add_library(${target} INTERFACE)
    engine_set_cxx23(${target} INTERFACE)

    if(ENGINE_HDR_PUBLIC_INCLUDE_DIRS)
        target_include_directories(${target} INTERFACE ${ENGINE_HDR_PUBLIC_INCLUDE_DIRS})
    endif()

    if(ENGINE_HDR_PUBLIC_DEPS)
        target_link_libraries(${target} INTERFACE ${ENGINE_HDR_PUBLIC_DEPS})
    endif()
endfunction()

# Gives <target>, a windowed application called <name>, the engine's icon
# the way each desktop platform reads one: a resource in the .exe, a file in
# the .app bundle, and on Linux a line in the desktop entry, which
# engine_add_executable_target writes.
function(engine_add_app_icon target name)
    cmake_path(GET ENGINE_APP_ICON_FILE FILENAME icon)
    if(ENGINE_TARGET_PLATFORM STREQUAL "Win64")
        # An object library of its own, because the C++ warning flags of the
        # executable are errors to a resource compiler.
        set(_resources "${CMAKE_CURRENT_BINARY_DIR}/${target}.rc")
        configure_file("${ENGINE_WINDOWS_APP_RESOURCES}" "${_resources}" @ONLY)
        set_source_files_properties("${_resources}" PROPERTIES
            OBJECT_DEPENDS "${ENGINE_APP_ICON_FILE}")
        add_library(${target}_resources OBJECT "${_resources}")
        set_property(TARGET ${target}_resources PROPERTY COMPILE_OPTIONS "")
        # Found by its folder rather than by a path in the file, which a
        # resource compiler would read in the machine's code page.
        cmake_path(GET ENGINE_APP_ICON_FILE PARENT_PATH _icon_folder)
        target_include_directories(${target}_resources PRIVATE
            "${_icon_folder}")
        add_dependencies(${target}_resources engine_app_icon_file)
        target_sources(${target} PRIVATE
            $<TARGET_OBJECTS:${target}_resources>)
    elseif(ENGINE_TARGET_PLATFORM STREQUAL "macOS")
        set_source_files_properties("${ENGINE_APP_ICON_FILE}" PROPERTIES
            GENERATED TRUE
            MACOSX_PACKAGE_LOCATION Resources)
        target_sources(${target} PRIVATE "${ENGINE_APP_ICON_FILE}")
        set_target_properties(${target} PROPERTIES
            MACOSX_BUNDLE_ICON_FILE "${icon}")
    endif()
    add_dependencies(${target} engine_app_icon_file)
endfunction()

function(engine_add_executable_target target)
    set(options)
    set(oneValueArgs GUI RUNTIME_OUTPUT_DIRECTORY)
    set(multiValueArgs SOURCES PUBLIC_INCLUDE_DIRS PRIVATE_INCLUDE_DIRS PUBLIC_DEPS PRIVATE_DEPS COMPILE_DEFINITIONS)
    cmake_parse_arguments(ENGINE_EXE "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

    if(NOT ENGINE_EXE_SOURCES)
        message(FATAL_ERROR "engine_add_executable_target(${target}) requires SOURCES")
    endif()

    add_executable(${target} ${ENGINE_EXE_SOURCES})
    if(WIN32)
        target_sources(${target} PRIVATE "${ENGINE_WINDOWS_UTF8_MANIFEST}")
    endif()
    # GUI <name>: a windowed application, shown to a person as <name> under
    # the engine's icon, that runs without a terminal on every desktop
    # platform, each the way that platform defines it:
    # - Windows: the GUI subsystem, so no console window opens beside it
    #   (what SDL3's SDL_main.h and every shipping engine do). The entry
    #   point stays the portable int main: the CRT's mainCRTStartup calls
    #   it, with the UTF-8 argv the manifest above gives, so no WinMain and
    #   no SDL reach app code.
    # - macOS: an .app bundle; Finder opens a bare executable in Terminal
    #   and launches a bundle as an application.
    # - Linux: a freedesktop desktop entry beside the binary with
    #   Terminal=false, which is what launchers and file managers run; its
    #   Path key starts the application in its own directory, where the
    #   build copied its content.
    if(ENGINE_EXE_GUI AND (ENGINE_TARGET_PLATFORM STREQUAL "Win64"))
        set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE TRUE)
        if(MSVC)
            target_link_options(${target} PRIVATE "/ENTRY:mainCRTStartup")
        else()
            target_link_options(${target} PRIVATE "-Wl,--entry,mainCRTStartup")
        endif()
    elseif(ENGINE_EXE_GUI AND (ENGINE_TARGET_PLATFORM STREQUAL "macOS"))
        set_target_properties(${target} PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_BUNDLE_NAME "${ENGINE_EXE_GUI}"
            MACOSX_BUNDLE_GUI_IDENTIFIER "org.engine.${target}")
    elseif(ENGINE_EXE_GUI AND (ENGINE_TARGET_PLATFORM STREQUAL "Linux"))
        file(GENERATE
            OUTPUT "$<TARGET_FILE_DIR:${target}>/${target}.desktop"
            CONTENT "[Desktop Entry]
Type=Application
Name=${ENGINE_EXE_GUI}
Icon=${ENGINE_APP_ICON_FILE}
Exec=\"$<TARGET_FILE:${target}>\"
Path=$<TARGET_FILE_DIR:${target}>
Terminal=false
Categories=Development;
")
    endif()
    if(ENGINE_EXE_GUI AND NOT (ENGINE_TARGET_PLATFORM STREQUAL "Web"))
        engine_add_app_icon(${target} "${ENGINE_EXE_GUI}")
    endif()
    engine_set_cxx23(${target} PRIVATE)
    engine_apply_strict_compile_options(${target})

    if(ENGINE_EXE_PUBLIC_INCLUDE_DIRS)
        target_include_directories(${target} PUBLIC ${ENGINE_EXE_PUBLIC_INCLUDE_DIRS})
    endif()

    if(ENGINE_EXE_PRIVATE_INCLUDE_DIRS)
        target_include_directories(${target} PRIVATE ${ENGINE_EXE_PRIVATE_INCLUDE_DIRS})
    endif()

    if(ENGINE_EXE_PUBLIC_DEPS)
        target_link_libraries(${target} PUBLIC ${ENGINE_EXE_PUBLIC_DEPS})
    endif()

    if(ENGINE_EXE_PRIVATE_DEPS)
        target_link_libraries(${target} PRIVATE ${ENGINE_EXE_PRIVATE_DEPS})
    endif()

    if(ENGINE_EXE_COMPILE_DEFINITIONS)
        target_compile_definitions(${target} PRIVATE ${ENGINE_EXE_COMPILE_DEFINITIONS})
    endif()

    if(ENGINE_EXE_RUNTIME_OUTPUT_DIRECTORY)
        set_target_properties(${target} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${ENGINE_EXE_RUNTIME_OUTPUT_DIRECTORY}"
        )
    endif()
endfunction()

# Web only: links <target> as an .html page from <shell> with the sample
# project's content preloaded at assets/ and the engine content tree,
# host-cooked shaders included, at engine_assets/: the roots a default
# EngineConfig mounts from the page's working directory.
function(engine_package_web_page target shell)
    set_target_properties(${target} PROPERTIES
        SUFFIX ".html"
        LINK_DEPENDS "${ENGINE_WEB_COOK_STAMP}")
    target_link_options(${target} PRIVATE
        "SHELL:--preload-file ${ENGINE_SAMPLE_PROJECT_OUTPUT_DIR}/assets@assets"
        "SHELL:--preload-file ${ENGINE_ENGINE_ASSET_OUTPUT_DIR}@engine_assets"
        "SHELL:--shell-file ${shell}")
    add_dependencies(${target} copy_sample_project copy_engine_assets
        web_cooked_shaders)
endfunction()

function(engine_add_test_executable target)
    set(options)
    set(oneValueArgs LABELS)
    set(multiValueArgs SOURCES PUBLIC_INCLUDE_DIRS PRIVATE_INCLUDE_DIRS PUBLIC_DEPS PRIVATE_DEPS COMPILE_DEFINITIONS)
    cmake_parse_arguments(ENGINE_TEST "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

    engine_add_executable_target(${target}
        SOURCES ${ENGINE_TEST_SOURCES}
        PUBLIC_INCLUDE_DIRS ${ENGINE_TEST_PUBLIC_INCLUDE_DIRS}
        PRIVATE_INCLUDE_DIRS ${ENGINE_TEST_PRIVATE_INCLUDE_DIRS}
        PUBLIC_DEPS ${ENGINE_TEST_PUBLIC_DEPS}
        PRIVATE_DEPS ${ENGINE_TEST_PRIVATE_DEPS}
        COMPILE_DEFINITIONS ${ENGINE_TEST_COMPILE_DEFINITIONS}
    )

    add_test(NAME ${target} COMMAND ${target})
    if(ENGINE_TEST_LABELS)
        set_tests_properties(${target} PROPERTIES LABELS "${ENGINE_TEST_LABELS}")
    endif()
endfunction()

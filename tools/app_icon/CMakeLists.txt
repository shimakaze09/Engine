# Builds engine_app_icon, a host tool that writes the engine's icon as each
# desktop platform's own kind of icon file, and runs it for the platform
# being built. The windowed applications carry the file it writes
# (engine_add_executable_target's GUI), so the icon has one definition,
# engine/core/app_icon.h, whichever program or platform shows it.

engine_add_executable_target(engine_app_icon
    SOURCES
    main.cpp
    icon_files.cpp
    icon_files.h
    PRIVATE_INCLUDE_DIRS
    ${ENGINE_STB_INCLUDE_DIR}
    PRIVATE_DEPS
    engine_core
)
engine_optimize_host_tool(engine_app_icon)

if(ENGINE_TARGET_PLATFORM STREQUAL "Win64")
    set(_engine_icon_file "${CMAKE_CURRENT_BINARY_DIR}/engine.ico")
elseif(ENGINE_TARGET_PLATFORM STREQUAL "macOS")
    set(_engine_icon_file "${CMAKE_CURRENT_BINARY_DIR}/engine.icns")
else()
    set(_engine_icon_file "${CMAKE_CURRENT_BINARY_DIR}/engine.png")
endif()
add_custom_command(
    OUTPUT "${_engine_icon_file}"
    COMMAND engine_app_icon "${_engine_icon_file}"
    DEPENDS engine_app_icon
    COMMENT "Drawing the application icon"
    VERBATIM)
add_custom_target(engine_app_icon_file DEPENDS "${_engine_icon_file}")

# Read by engine_add_executable_target.
set(ENGINE_APP_ICON_FILE "${_engine_icon_file}" PARENT_SCOPE)

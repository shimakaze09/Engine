# Configures app build settings for the Engine repository.

# GUI: the editor is a windowed application that runs without a terminal
# on every desktop platform (see engine_add_executable_target).
engine_add_executable_target(engine_editor_app
    GUI "Engine Editor"
    SOURCES
    main.cpp
    PRIVATE_DEPS
    engine_runtime
    RUNTIME_OUTPUT_DIRECTORY
    "${CMAKE_BINARY_DIR}"
)

# engine_runtime provides the main bootstrap/run/shutdown API.
# engine_editor is pulled in via WHOLE_ARCHIVE so its static initializer
# fires and registers the EditorBridge before bootstrap() is called.
target_link_libraries(engine_editor_app
    PRIVATE
    $<LINK_LIBRARY:WHOLE_ARCHIVE,engine_editor>
)

# Web: ship as an .html page from the share shell.
if(ENGINE_TARGET_PLATFORM STREQUAL "Web")
    engine_package_web_page(engine_editor_app
        "${ENGINE_ENGINE_ASSET_SOURCE_DIR}/web/shell.html")
endif()

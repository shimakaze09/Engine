# Configures scripting build settings for the Engine repository.

find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(ENGINE_BINDGEN_SCRIPT ${CMAKE_SOURCE_DIR}/tools/binding_generator/generate_bindings.py)
set(ENGINE_BINDGEN_INPUT engine/scripting/bindable_api.h)
set(ENGINE_BINDGEN_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/generated_bindings.cpp)

add_custom_command(
    OUTPUT ${ENGINE_BINDGEN_OUTPUT}
    COMMAND ${Python3_EXECUTABLE} ${ENGINE_BINDGEN_SCRIPT} ${ENGINE_BINDGEN_INPUT} -o ${ENGINE_BINDGEN_OUTPUT}
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/include
    DEPENDS
    ${ENGINE_BINDGEN_SCRIPT}
    ${CMAKE_CURRENT_SOURCE_DIR}/include/engine/scripting/bindable_api.h
    COMMENT "Generating Lua bindings (generated_bindings.cpp)"
    VERBATIM
)

engine_add_module_library(engine_scripting
    SOURCES
    src/scripting.cpp
    src/script_property_scan.cpp
    src/script_property_bindings.cpp
    src/deterministic_math_library.cpp
    src/interpolation_math_library.cpp
    src/lua_math_values.cpp
    src/animation_bindings.cpp
    src/asset_bindings.cpp
    src/audio_bindings.cpp
    src/effects_bindings.cpp
    src/binding_util.cpp
    src/callback_slots.cpp
    src/script_chunk.cpp
    src/script_function.cpp
    src/lua_definitions.cpp
    src/body_bindings.cpp
    src/camera_bindings.cpp
    src/entity_lifecycle_bindings.cpp
    src/light_bindings.cpp
    src/random_bindings.cpp
    src/mesh_material_bindings.cpp
    src/render_layer_bindings.cpp
    src/physics_bindings.cpp
    src/physics_query_bindings.cpp
    src/navigation_bindings.cpp
    src/component_view_bindings.cpp
    src/service_namespaces.cpp
    src/script_namespaces.cpp
    src/console_commands.cpp
    src/collision_bindings.cpp
    src/coroutine_bindings.cpp
    src/debug_bindings.cpp
    src/deferred_mutations.cpp
    src/entity_handle.cpp
    src/entity_pool_bindings.cpp
    src/entity_script_bindings.cpp
    src/game_bindings.cpp
    src/input_bindings.cpp
    src/lua_state.cpp
    src/persist_bindings.cpp
    src/reload_transaction.cpp
    src/script_reload.cpp
    src/runtime_binding.cpp
    src/scene_bindings.cpp
    src/timer_bindings.cpp
    src/lua_timers.cpp
    src/touch_bindings.cpp
    src/dap_server.cpp
    src/dap_source.cpp
    ${ENGINE_BINDGEN_OUTPUT}
    PUBLIC_INCLUDE_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    # PRIVATE: the generated bindings, built outside src/, register through
    # src/script_function.h.
    PRIVATE_INCLUDE_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    PUBLIC_DEPS
    engine_core
    engine_math
    # PUBLIC: script_property_scan.h names an asset property's kind as a
    # content::AssetTypeTag.
    engine_content
    PRIVATE_DEPS
    # PRIVATE: no scripting public header includes a Lua header — the
    # hard rule keeps Lua types out of them — so nothing upstream should
    # be able to include lua.h through scripting's usage requirements.
    engine_lua
    PCH src/pch.h
)
engine_add_test_hooks(engine_scripting SOURCES scripting_test_hooks.cpp)

if(WIN32)
    target_link_libraries(engine_scripting PRIVATE ws2_32)
endif()

add_dependencies(engine_scripting engine_lua)

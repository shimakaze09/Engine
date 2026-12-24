// Render layers and shadows from Lua end to end (#1492): a real
// engine::bootstrap() and EnginePipeline in player mode run a scene with a
// mesh, a camera and an entity carrying a directional-or-point Light and a
// Point Light, and a script that begins play checks that:
// - get_render_layers, get_cast_shadows, get_receive_shadows,
//   get_camera_culling_mask and get_light_culling_mask read the defaults;
// - each setter's value reads back in the same frame, through the queue;
// - a mask that is negative, past 32 bits or fractional, and a shadow
//   switch that is a number, are refused and leave the field unchanged;
// - a getter or setter on an entity without the component answers nil or
//   false.
// The World holds every written value once the frame commits.

#include "../asset_root.h"
#include "engine/engine.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"
#include "engine/scripting/bindable_api.h"
#include "engine_pipeline_test_hooks.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string>

namespace {

constexpr const char *kScriptPath = "lua_render_layers.lua";
constexpr const char *kScenePath = "lua_render_layers.scene";
// One letter per check, a to k in the script's order.
constexpr const char *kExpected = "abcdefghijk";

int g_failures = 0;

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

// Each passing check appends its letter, so the final state names exactly
// which ones failed by their absence.
constexpr const char *kScript =
    "local M = {}\n"
    "function M.on_begin_play(self)\n"
    "    local passed = {}\n"
    "    local function expect(ok, name)\n"
    "        if ok then passed[#passed + 1] = name end\n"
    "    end\n"
    "    local mesh = engine.find_entity_by_name(\"Mesh\")\n"
    "    local cam = engine.find_entity_by_name(\"Cam\")\n"
    "    local lamp = engine.find_entity_by_name(\"Lamp\")\n"
    "    expect(engine.get_render_layers(mesh) == 1 and\n"
    "           engine.get_cast_shadows(mesh) == true and\n"
    "           engine.get_receive_shadows(mesh) == true, \"a\")\n"
    "    expect(engine.set_render_layers(mesh, 0x80000006) and\n"
    "           engine.get_render_layers(mesh) == 0x80000006, \"b\")\n"
    "    expect(engine.set_render_layers(mesh, -1) == false and\n"
    "           engine.set_render_layers(mesh, 0x100000000) == false and\n"
    "           engine.set_render_layers(mesh, 1.5) == false and\n"
    "           engine.get_render_layers(mesh) == 0x80000006, \"c\")\n"
    "    expect(engine.set_cast_shadows(mesh, false) and\n"
    "           engine.get_cast_shadows(mesh) == false, \"d\")\n"
    "    expect(engine.set_receive_shadows(mesh, 0) == false and\n"
    "           engine.set_receive_shadows(mesh, false) and\n"
    "           engine.get_receive_shadows(mesh) == false, \"e\")\n"
    "    expect(engine.get_camera_culling_mask(cam) == 0xFFFFFFFF and\n"
    "           engine.set_camera_culling_mask(cam, 3) and\n"
    "           engine.get_camera_culling_mask(cam) == 3, \"f\")\n"
    "    expect(engine.set_camera_culling_mask(mesh, 3) == false and\n"
    "           engine.get_camera_culling_mask(mesh) == nil, \"g\")\n"
    "    expect(engine.get_light_culling_mask(lamp) == 0xFFFFFFFF and\n"
    "           engine.set_light_culling_mask(lamp, 5) and\n"
    "           engine.get_light_culling_mask(lamp) == 5, \"h\")\n"
    "    expect(engine.set_light_culling_mask(mesh, 1) == false and\n"
    "           engine.get_light_culling_mask(mesh) == nil, \"i\")\n"
    "    expect(engine.get_render_layers(lamp) == nil and\n"
    "           engine.set_cast_shadows(lamp, true) == false, \"j\")\n"
    "    expect(engine.get_render_layers(nil) == nil and\n"
    "           engine.set_render_layers(nil, 1) == false, \"k\")\n"
    "    engine.set_game_state(table.concat(passed))\n"
    "end\n"
    "return M\n";

bool write_script() noexcept {
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, kScriptPath, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(kScriptPath, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::size_t length = std::strlen(kScript);
  const bool ok = std::fwrite(kScript, 1U, length, file) == length;
  std::fclose(file);
  return ok;
}

void remove_fixtures() noexcept {
  static_cast<void>(std::remove(kScriptPath));
  static_cast<void>(std::remove(kScenePath));
}

/// A scene object named `name`, or kInvalidEntity.
engine::runtime::Entity named(engine::runtime::World &world,
                              const char *name) noexcept {
  const engine::runtime::Entity entity = world.create_scene_object();
  engine::runtime::NameComponent nameComponent{};
  std::snprintf(nameComponent.name, sizeof(nameComponent.name), "%s", name);
  return ((entity != engine::runtime::kInvalidEntity) &&
          world.add_name_component(entity, nameComponent))
             ? entity
             : engine::runtime::kInvalidEntity;
}

/// Authors the scene: "Mesh", "Cam", "Lamp" (a Light and a Point Light)
/// and the scripted entity, every field at its default.
bool write_scene() noexcept {
  std::unique_ptr<engine::runtime::World> author(new (std::nothrow)
                                                     engine::runtime::World());
  if (author == nullptr) {
    return false;
  }
  const engine::runtime::Entity mesh = named(*author, "Mesh");
  const engine::runtime::Entity cam = named(*author, "Cam");
  const engine::runtime::Entity lamp = named(*author, "Lamp");
  const engine::runtime::Entity scripted = author->create_scene_object();
  engine::runtime::ScriptComponent script{};
  std::snprintf(script.behaviours[0].scriptPath,
                sizeof(script.behaviours[0].scriptPath), "%s", kScriptPath);
  engine::runtime::LightComponent light{};
  light.type = engine::runtime::LightType::Point;
  return (mesh != engine::runtime::kInvalidEntity) &&
         (cam != engine::runtime::kInvalidEntity) &&
         (lamp != engine::runtime::kInvalidEntity) &&
         (scripted != engine::runtime::kInvalidEntity) &&
         author->add_mesh_component(mesh, engine::runtime::MeshComponent{}) &&
         author->add_camera_component(cam,
                                      engine::runtime::CameraComponent{}) &&
         author->add_light_component(lamp, light) &&
         author->add_point_light_component(
             lamp, engine::runtime::PointLightComponent{}) &&
         author->add_script_component(scripted, script) &&
         engine::runtime::save_scene(*author, kScenePath);
}

void set_player_env() noexcept {
#ifdef _WIN32
  static_cast<void>(_putenv_s("ENGINE_CVAR_app_player_mode", "1"));
#else
  static_cast<void>(setenv("ENGINE_CVAR_app_player_mode", "1", 1));
#endif
}

const char *game_state() noexcept {
  const char *state = engine::scripting::bindable_get_game_state();
  return (state != nullptr) ? state : "";
}

/// The first entity named `name` in `world`.
engine::runtime::Entity find(engine::runtime::World &world,
                             const char *name) noexcept {
  engine::runtime::Entity found = engine::runtime::kInvalidEntity;
  world.for_each<engine::runtime::NameComponent>(
      [&](engine::runtime::Entity entity,
          const engine::runtime::NameComponent &component) {
        if ((found == engine::runtime::kInvalidEntity) &&
            (std::strcmp(component.name, name) == 0)) {
          found = entity;
        }
      });
  return found;
}

/// The World holds what the script wrote once the frame committed.
void check_committed(engine::runtime::World &world) noexcept {
  engine::runtime::MeshComponent mesh{};
  engine::runtime::CameraComponent camera{};
  engine::runtime::LightComponent light{};
  engine::runtime::PointLightComponent point{};
  const engine::runtime::Entity lamp = find(world, "Lamp");
  CHECK(world.get_mesh_component(find(world, "Mesh"), &mesh) &&
            (mesh.layers == 0x80000006U) && !mesh.castShadows &&
            !mesh.receiveShadows,
        "the mesh holds the layers and shadow switches written");
  CHECK(world.get_camera_component(find(world, "Cam"), &camera) &&
            (camera.cullingMask == 3U),
        "the camera holds the culling mask written");
  CHECK(world.get_light_component(lamp, &light) &&
            world.get_point_light_component(lamp, &point) &&
            (light.cullingMask == 5U) && (point.cullingMask == 5U),
        "both of the lamp's lights hold the culling mask written");
}

} // namespace

int main() {
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: could not locate bundled assets\n");
    return 1;
  }
  if (!write_script() || !write_scene()) {
    std::fprintf(stderr, "FAIL: write script and scene fixtures\n");
    remove_fixtures();
    return 1;
  }

  set_player_env();
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.editorScenePath = kScenePath;
  if (!engine::bootstrap(config)) {
    std::fprintf(stderr, "FAIL: bootstrap\n");
    remove_fixtures();
    return 2;
  }

  {
    engine::EnginePipeline pipeline;
    if (!pipeline.initialize(0U)) {
      std::fprintf(stderr, "FAIL: pipeline initialize\n");
      pipeline.teardown();
      engine::shutdown();
      remove_fixtures();
      return 3;
    }
    CHECK(pipeline.set_frame_delta_override(1.0 / 60.0),
          "the frame delta override is accepted");
    for (int frame = 0;
         (frame < 30) && (std::strcmp(game_state(), kExpected) != 0); ++frame) {
      CHECK(pipeline.execute_frame(), "frame runs");
    }
    CHECK(pipeline.execute_frame(), "the frame after the checks runs");
    const std::string finalState = game_state();
    CHECK(finalState == kExpected, "every check in the script passed");
    if (finalState != kExpected) {
      std::fprintf(stderr, "  passed: \"%s\"\n", finalState.c_str());
    }
    if (engine::EnginePipelineTestAccess::world(pipeline) != nullptr) {
      check_committed(*engine::EnginePipelineTestAccess::world(pipeline));
    } else {
      CHECK(false, "the pipeline has a World");
    }
    pipeline.teardown();
  }
  engine::shutdown();
  remove_fixtures();

  if (g_failures != 0) {
    std::fprintf(stderr, "lua_render_layers_test: %d failure(s)\n", g_failures);
    return 1;
  }
  std::printf("lua_render_layers_test: all checks passed\n");
  return 0;
}

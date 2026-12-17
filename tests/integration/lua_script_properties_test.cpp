// Script properties end to end (#134): a real engine::bootstrap() and
// EnginePipeline in player mode load an authored scene where three
// entities share one script that declares nine properties. "Tuned"
// carries overrides of seven of them, "Plain" carries none, and "Stale" a
// value whose type the script no longer declares and an enum value the
// script no longer lists. Each entity's
// on_begin_play reads its properties with engine.get_property and the last
// to finish reports "ok" or the first check that failed: an override wins,
// a missing one takes the script's default, each keeps Lua's integer or
// float subtype, an integer default of a float property reads as a float,
// a stale value falls back to the default, and an undeclared name is nil.
// A vec3 reads as an engine.vec3 and a color as an { r, g, b, a } table,
// their overrides having gone through the scene file, and an enum reads as
// its chosen string, its first value when it names no default, and an
// entity property as a handle to the entity it names, nil when empty or
// when that entity is gone, and an asset property as the id the asset it
// names has this session, nil when empty or when no asset carries it, and
// a component property as a view of that component of the entity it
// names, nil when that entity has none (#1319). Stale's refused values, and
// a value it stores for a name the script no longer declares, are each
// reported once by the script's path and the field's name as it begins
// play: the stored-only name, which no hook reads, shows the check runs
// then rather than on a read.

#include "../asset_root.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_metadata.h"
#include "engine/core/logging.h"
#include "engine/engine.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/scene_serializer.h"
#include "engine/runtime/world.h"
#include "engine/scripting/bindable_api.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string>

namespace {

constexpr const char *kScriptPath = "lua_script_properties.lua";
constexpr const char *kScenePath = "lua_script_properties.scene";

int g_failures = 0;

/// The warnings naming the fixture script, counted by the field each names.
struct PropertyReports final {
  int amplitude = 0;
  int gait = 0;
  int retired = 0;
};

bool names_field(const char *message, const char *quoted) noexcept {
  return (std::strstr(message, kScriptPath) != nullptr) &&
         (std::strstr(message, quoted) != nullptr);
}

void count_property_report(engine::core::LogLevel level, const char * /*channel*/,
                           const char *message, void *userData) noexcept {
  auto *reports = static_cast<PropertyReports *>(userData);
  if ((level != engine::core::LogLevel::Warning) || (message == nullptr)) {
    return;
  }
  reports->amplitude += names_field(message, "'amplitude'") ? 1 : 0;
  reports->gait += names_field(message, "'gait'") ? 1 : 0;
  reports->retired += names_field(message, "'retired'") ? 1 : 0;
}

#define CHECK(cond, msg)                                                       \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "FAIL: %s (line %d)\n", (msg), __LINE__);           \
      ++g_failures;                                                            \
    }                                                                          \
  } while (false)

constexpr const char *kScript =
    "local M = {}\n"
    "M.properties = {\n"
    "    speed = 0.25,\n"
    "    lives = { type = \"integer\", default = 3, min = 0 },\n"
    "    label = \"none\",\n"
    "    enabled = true,\n"
    "    amplitude = { type = \"float\", default = 2 },\n"
    "    offset = { type = \"vec3\", default = { 0, 1, 0 } },\n"
    "    tint = { type = \"color\", default = { 1, 0.5, 0 } },\n"
    "    gait = { type = \"enum\", values = { \"walk\", \"run\", \"fly\" },\n"
    "             default = \"run\" },\n"
    "    mode = { type = \"enum\", values = { \"idle\", \"busy\" } },\n"
    "    buddy = { type = \"entity\" },\n"
    "    look = { type = \"asset\", kind = \"mesh\" },\n"
    "    look_id = 0,\n"
    "    frame = { type = \"component\", of = \"Transform\" },\n"
    "    body = { type = \"component\", of = \"RigidBody\" },\n"
    "}\n"
    "local function vec_is(v, x, y, z)\n"
    "    return v ~= nil and v.x == x and v.y == y and v.z == z\n"
    "end\n"
    "local function color_is(c, r, g, b, a)\n"
    "    return type(c) == \"table\" and c.r == r and c.g == g and c.b == b\n"
    "        and c.a == a\n"
    "end\n"
    "local done = 0\n"
    "local function expect(ok, what)\n"
    "    if not ok then engine.set_game_state(what) error(what, 2) end\n"
    "end\n"
    "local function get(self, name) return engine.get_property(self, name) "
    "end\n"
    "function M.on_begin_play(self)\n"
    "    local tuned = engine.find_entity_by_name(\"Tuned\")\n"
    "    if self == tuned then\n"
    "        expect(tostring(get(self, \"speed\")) == \"3.0\", \"tuned "
    "speed\")\n"
    "        expect(tostring(get(self, \"lives\")) == \"5\", \"tuned lives\")\n"
    "        expect(get(self, \"label\") == \"Bob\", \"tuned label\")\n"
    "        expect(get(self, \"enabled\") == false, \"tuned enabled\")\n"
    "        expect(vec_is(get(self, \"offset\"), 1, 2, 3), \"tuned offset\")\n"
    "        expect(color_is(get(self, \"tint\"), 0.25, 0.5, 0.75, 1), "
    "\"tuned tint\")\n"
    "        expect(get(self, \"gait\") == \"fly\", \"tuned gait\")\n"
    "        local buddy = get(self, \"buddy\")\n"
    "        expect(buddy ~= nil and engine.get_name(buddy) == \"Plain\", "
    "\"tuned buddy\")\n"
    "        expect(tostring(get(self, \"frame\")) == "
    "\"ComponentView(Transform)\", \"tuned frame\")\n"
    "        expect(get(self, \"body\") == nil, \"buddy has no body\")\n"
    "        expect(get(self, \"look\") ~= nil and "
    "get(self, \"look\") == get(self, \"look_id\"), \"tuned look\")\n"
    "    else\n"
    "        expect(tostring(get(self, \"speed\")) == \"0.25\", \"default "
    "speed\")\n"
    "        expect(tostring(get(self, \"lives\")) == \"3\", \"default "
    "lives\")\n"
    "        expect(get(self, \"label\") == \"none\", \"default label\")\n"
    "        expect(get(self, \"enabled\") == true, \"default enabled\")\n"
    "        expect(vec_is(get(self, \"offset\"), 0, 1, 0), \"default "
    "offset\")\n"
    "        expect(color_is(get(self, \"tint\"), 1, 0.5, 0, 1), \"default "
    "tint\")\n"
    "        expect(get(self, \"gait\") == \"run\", \"default gait\")\n"
    "        expect(get(self, \"buddy\") == nil, \"empty or lost buddy\")\n"
    "        expect(get(self, \"look\") == nil, \"empty or unknown look\")\n"
    "        expect(get(self, \"frame\") == nil, \"empty frame\")\n"
    "    end\n"
    "    expect(tostring(get(self, \"amplitude\")) == \"2.0\", \"float "
    "default\")\n"
    "    expect(get(self, \"mode\") == \"idle\", \"first enum value\")\n"
    "    expect(get(self, \"missing\") == nil, \"undeclared is nil\")\n"
    "    done = done + 1\n"
    "    if done == 3 then engine.set_game_state(\"ok\") end\n"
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

engine::runtime::ScriptPropertyValue value_of(float value) noexcept {
  engine::runtime::ScriptPropertyValue out{};
  out.type = engine::runtime::ScriptPropertyType::Float;
  out.floatValue = value;
  return out;
}

/// Adds a named scene object running the script, with `overrides`.
bool add_scripted(engine::runtime::World &world, const char *name,
                  const engine::runtime::ScriptPropertiesComponent *overrides,
                  engine::runtime::Entity *out = nullptr) noexcept {
  const engine::runtime::Entity entity = world.create_scene_object();
  if (out != nullptr) {
    *out = entity;
  }
  engine::runtime::NameComponent nameComponent{};
  std::snprintf(nameComponent.name, sizeof(nameComponent.name), "%s", name);
  engine::runtime::ScriptComponent script{};
  std::snprintf(script.behaviours[0].scriptPath, sizeof(script.behaviours[0].scriptPath), "%s",
                kScriptPath);
  return (entity != engine::runtime::kInvalidEntity) &&
         world.add_name_component(entity, nameComponent) &&
         world.add_script_component(entity, script) &&
         ((overrides == nullptr) ||
          world.add_script_properties(entity, *overrides));
}

/// Adds to `entity`'s overrides an entity property `name` naming
/// `persistentId`.
bool link_entity(engine::runtime::World &world, engine::runtime::Entity entity,
                 const char *name, std::uint32_t persistentId) noexcept {
  engine::runtime::ScriptPropertiesComponent set{};
  static_cast<void>(world.get_script_properties(entity, &set));
  engine::runtime::ScriptPropertyValue target{};
  target.type = engine::runtime::ScriptPropertyType::Entity;
  target.entity = persistentId;
  return engine::runtime::script_properties_set(&set, 0U, name, target) &&
         world.add_script_properties(entity, set);
}

/// Adds to `entity`'s overrides an asset property `look` naming `text`
/// ("<guid>#<local id>") and, when `id` is not 0, an integer `look_id`
/// holding the id that asset should read as.
bool link_look(engine::runtime::World &world, engine::runtime::Entity entity,
               const char *text, std::uint64_t id) noexcept {
  engine::runtime::ScriptPropertiesComponent set{};
  static_cast<void>(world.get_script_properties(entity, &set));
  engine::runtime::ScriptPropertyValue look{};
  look.type = engine::runtime::ScriptPropertyType::Asset;
  engine::runtime::ScriptPropertyValue lookId{};
  lookId.type = engine::runtime::ScriptPropertyType::Integer;
  lookId.integerValue = static_cast<std::int64_t>(id);
  return engine::content::parse_asset_ref(text, &look.asset) &&
         engine::runtime::script_properties_set(&set, 0U, "look", look) &&
         ((id == 0U) || engine::runtime::script_properties_set(
                            &set, 0U, "look_id", lookId)) &&
         world.add_script_properties(entity, set);
}

bool write_scene() noexcept {
  using engine::runtime::ScriptPropertyType;
  using engine::runtime::ScriptPropertyValue;
  std::unique_ptr<engine::runtime::World> author(new (std::nothrow)
                                                     engine::runtime::World());
  if (author == nullptr) {
    return false;
  }
  engine::runtime::ScriptPropertiesComponent tuned{};
  engine::runtime::Entity tunedEntity{};
  engine::runtime::Entity plainEntity{};
  engine::runtime::Entity staleEntity{};
  ScriptPropertyValue lives{};
  lives.type = ScriptPropertyType::Integer;
  lives.integerValue = 5;
  ScriptPropertyValue label{};
  label.type = ScriptPropertyType::String;
  std::snprintf(label.text, sizeof(label.text), "%s", "Bob");
  ScriptPropertyValue enabled{};
  enabled.type = ScriptPropertyType::Bool;
  enabled.boolValue = false;
  ScriptPropertyValue offset{};
  offset.type = ScriptPropertyType::Vec3;
  offset.vector[0] = 1.0F;
  offset.vector[1] = 2.0F;
  offset.vector[2] = 3.0F;
  ScriptPropertyValue tint{};
  tint.type = ScriptPropertyType::Color;
  tint.vector[0] = 0.25F;
  tint.vector[1] = 0.5F;
  tint.vector[2] = 0.75F;
  tint.vector[3] = 1.0F;
  ScriptPropertyValue gait{};
  gait.type = ScriptPropertyType::String;
  std::snprintf(gait.text, sizeof(gait.text), "%s", "fly");
  ScriptPropertyValue unlisted = gait;
  std::snprintf(unlisted.text, sizeof(unlisted.text), "%s", "swim");
  engine::runtime::ScriptPropertiesComponent stale{};
  ScriptPropertyValue wrongType{};
  wrongType.type = ScriptPropertyType::String;
  std::snprintf(wrongType.text, sizeof(wrongType.text), "%s", "far");
  return engine::runtime::script_properties_set(&tuned, 0U, "speed",
                                                value_of(3.0F)) &&
         engine::runtime::script_properties_set(&tuned, 0U, "lives", lives) &&
         engine::runtime::script_properties_set(&tuned, 0U, "label", label) &&
         engine::runtime::script_properties_set(&tuned, 0U, "enabled",
                                                enabled) &&
         engine::runtime::script_properties_set(&tuned, 0U, "offset", offset) &&
         engine::runtime::script_properties_set(&tuned, 0U, "tint", tint) &&
         engine::runtime::script_properties_set(&tuned, 0U, "gait", gait) &&
         engine::runtime::script_properties_set(&stale, 0U, "gait", unlisted) &&
         engine::runtime::script_properties_set(&stale, 0U, "amplitude",
                                                wrongType) &&
         // A name the script does not declare: stored, never read.
         engine::runtime::script_properties_set(&stale, 0U, "retired",
                                                value_of(1.0F)) &&
         add_scripted(*author, "Tuned", &tuned, &tunedEntity) &&
         add_scripted(*author, "Plain", nullptr, &plainEntity) &&
         link_entity(*author, tunedEntity, "buddy",
                     author->persistent_id(plainEntity)) &&
         // Plain carries a Transform and no RigidBody: the frame reads as a
         // view of its Transform, the body as nil.
         link_entity(*author, tunedEntity, "frame",
                     author->persistent_id(plainEntity)) &&
         link_entity(*author, tunedEntity, "body",
                     author->persistent_id(plainEntity)) &&
         // The engine content's triangle mesh, by the identity its cook
         // stamp gives it: it reads as the id its path has.
         link_look(*author, tunedEntity,
                   "b556daf3-7c19-40a2-a93f-a22d07afea4a#432408a2e33116bc",
                   engine::content::make_asset_id_from_path(
                       "engine/triangle.mesh")) &&
         add_scripted(*author, "Stale", &stale, &staleEntity) &&
         // An id no entity of the scene has: a reference left dangling.
         link_entity(*author, staleEntity, "buddy", 9999U) &&
         // An identity no catalogued asset carries.
         link_look(*author, staleEntity,
                   "00000000-0000-4000-8000-000000000001#0000000000000001",
                   0U) &&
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
    PropertyReports reports{};
    CHECK(engine::core::log_register_sink(&count_property_report, &reports),
          "the report sink registers");
    for (int frame = 0; (frame < 10) && (std::strcmp(game_state(), "ok") != 0);
         ++frame) {
      CHECK(pipeline.execute_frame(), "frame runs");
    }
    engine::core::log_unregister_sink(&count_property_report, &reports);
    const std::string state = game_state();
    CHECK(state == "ok", "every property check in the script passed");
    if (state != "ok") {
      std::fprintf(stderr, "  game state: \"%s\"\n", state.c_str());
    }
    CHECK(reports.amplitude == 1, "the wrong-typed value is reported once");
    CHECK(reports.gait == 1, "the unlisted enum value is reported once");
    CHECK(reports.retired == 1,
          "a stored value of an undeclared name is reported at begin-play");
    pipeline.teardown();
  }
  engine::shutdown();
  remove_fixtures();

  if (g_failures != 0) {
    std::fprintf(stderr, "lua_script_properties_test: %d failure(s)\n",
                 g_failures);
    return 1;
  }
  std::printf("lua_script_properties_test: all checks passed\n");
  return 0;
}

// Verifies the parameter values material documents author for their
// program (#899): the loader reads a document's "parameters" object, by
// name, as numbers and two- to four-component vectors, and refuses a
// malformed one, naming why; a material inherits its parent's values the
// way it inherits every other field, each of its own replacing the
// parent's of that name and null dropping it; bind_material_parameters
// gives each material whose chain authors values a block for the program
// its shading model draws through, holding the values that program
// declares, and leaves out, with a Warning, a value it does not declare
// or declares as another type; and the forward flush's material upload
// sends a document's value to that program's draws only. A texture value
// names a catalogued texture, which the texture resolve loads, binds once
// it has, and keeps while a value names it. A save that is not given the
// material's values keeps the document's; one that is writes them by
// name, in place of the document's.

#include "engine/renderer/material_loader.h"

#include "command_buffer_context.h"
#include "command_buffer_flush_internal.h"
#include "engine/content/asset_catalog.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/asset_database.h"
#include "engine/renderer/command_buffer_builder.h"
#include "engine/renderer/material_inheritance.h"
#include "engine/renderer/material_writer.h"
#include "engine/renderer/program_parameters.h"
#include "engine/renderer/render_device.h"
#include "forward_programs_state.h"

#include "../fake_render_device.h"
#include "../material_ref_fixture.h"
#include "../test_harness.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace {

namespace r = engine::renderer;
namespace c = engine::content;
using engine::math::Vec4;

engine::tests::TestContext g_tests;
c::AssetCatalog *g_catalog = nullptr;
std::vector<std::string> g_messages;
/// Every fixture file written, removed when the run ends.
std::vector<std::string> g_written;

void capture(engine::core::LogLevel level, const char *, const char *message,
             void *) noexcept {
  if (level >= engine::core::LogLevel::Warning) {
    g_messages.emplace_back(message);
  }
}

bool logged(const char *fragment) noexcept {
  for (const std::string &message : g_messages) {
    if (message.find(fragment) != std::string::npos) {
      return true;
    }
  }
  return false;
}

bool write_file(const char *path, const char *text) noexcept {
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::size_t size = std::strlen(text);
  const bool ok = std::fwrite(text, 1U, size, file) == size;
  std::fclose(file);
  return ok;
}

/// Writes `text` as material `name` under the test mount and loads it.
std::expected<c::AssetId, r::MaterialLoadError>
load(r::AssetDatabase *database, const char *name, const char *text) noexcept {
  const std::string path = std::string(name) + ".json";
  const std::string virtualPath = "mat/" + path;
  if (!write_file(path.c_str(), text)) {
    return std::unexpected(r::MaterialLoadError::Io);
  }
  g_written.push_back(path);
  static_cast<void>(
      engine::tests::catalog_material(g_catalog, virtualPath.c_str()));
  return r::load_material_asset(database, g_catalog, virtualPath.c_str());
}

bool value_is(const r::AuthoredParameter *value, r::AuthoredParameterKind kind,
              Vec4 expected) noexcept {
  return (value != nullptr) && (value->kind == kind) &&
         (value->value.x == expected.x) && (value->value.y == expected.y) &&
         (value->value.z == expected.z) && (value->value.w == expected.w);
}

void check_read(r::AssetDatabase *database) noexcept {
  const auto id = load(database, "params_read",
                       "{\"version\":4,\"parameters\":{\"u_rimColor\":"
                       "[1,0.5,0.25,1],\"u_rimWidth\":0.3,\"u_offset\":[1,2],"
                       "\"u_tint\":[0.1,0.2,0.3]}}");
  const r::MaterialParameterValues *values =
      id.has_value() ? r::find_material_parameter_values(database, *id)
                     : nullptr;
  g_tests.check((values != nullptr) && (values->count == 4U),
                "a document's four parameters are read");
  if (values == nullptr) {
    return;
  }
  g_tests.check(
      value_is(r::find_authored_parameter(*values, "u_rimColor"),
               r::AuthoredParameterKind::Vec4, Vec4(1.0F, 0.5F, 0.25F, 1.0F)) &&
          value_is(r::find_authored_parameter(*values, "u_rimWidth"),
                   r::AuthoredParameterKind::Float, Vec4(0.3F, 0, 0, 0)) &&
          value_is(r::find_authored_parameter(*values, "u_offset"),
                   r::AuthoredParameterKind::Vec2, Vec4(1.0F, 2.0F, 0, 0)) &&
          value_is(r::find_authored_parameter(*values, "u_tint"),
                   r::AuthoredParameterKind::Vec3, Vec4(0.1F, 0.2F, 0.3F, 0)),
      "each value keeps its shape and components exactly");
}

void check_refusals(r::AssetDatabase *database) noexcept {
  std::string seventeen = "{\"version\":4,\"parameters\":{";
  for (int i = 0; i < 17; ++i) {
    seventeen +=
        (i == 0 ? "" : ",") + std::string("\"u_p") + std::to_string(i) + "\":1";
  }
  seventeen += "}}";
  const struct {
    const char *text;
    const char *why;
  } cases[] = {
      {"{\"version\":4,\"parameters\":[1]}", "must be an object"},
      {"{\"version\":4,\"parameters\":{\"u_abcdefghijklmnopqrstuvwxyz01234\":"
       "1}}",
       "longer than 31"},
      {"{\"version\":4,\"parameters\":{\"\":1}}", "empty"},
      {"{\"version\":4,\"parameters\":{\"u_a\":1,\"u_a\":2}}", "named twice"},
      {"{\"version\":4,\"parameters\":{\"u_a\":[1]}}", "not a number"},
      {"{\"version\":4,\"parameters\":{\"u_a\":[1,2,3,4,5]}}", "not a number"},
      {"{\"version\":4,\"parameters\":{\"u_a\":true}}", "not a number"},
      {"{\"version\":4,\"parameters\":{\"u_a\":null}}", "not a number"},
      {"{\"version\":4,\"parameters\":{\"u_a\":\"x\"}}",
       "u_a is not an asset reference"},
      {seventeen.c_str(), "more than 16"},
  };
  int refused = 0;
  int named = 0;
  for (const auto &row : cases) {
    g_messages.clear();
    const auto id = load(database, "params_refused", row.text);
    refused += id.has_value() ? 0 : 1;
    named += logged(row.why) ? 1 : 0;
  }
  constexpr int kCases = static_cast<int>(sizeof(cases) / sizeof(cases[0]));
  g_tests.check(refused == kCases,
                "a malformed parameters object, name or value is refused");
  g_tests.check(named == kCases, "each refusal names why");
}

void check_inheritance(r::AssetDatabase *database) noexcept {
  const auto parent = load(database, "params_parent",
                           "{\"version\":4,\"parameters\":{\"u_a\":1,"
                           "\"u_b\":[1,2]}}");
  const engine::tests::MaterialRefText parentRef =
      engine::tests::catalog_material(g_catalog, "mat/params_parent.json");
  char child[256] = {};
  std::snprintf(child, sizeof(child),
                "{\"version\":4,\"parent\":\"%s\",\"parameters\":{\"u_b\":"
                "[3,4],\"u_c\":2,\"u_a\":null}}",
                parentRef.text);
  const auto childId = load(database, "params_child", child);
  r::MaterialParameterValues resolved{};
  g_tests.check(parent.has_value() && childId.has_value() &&
                    r::resolve_material_parameter_values(database, g_catalog,
                                                         *childId, &resolved),
                "a child of a parameterized parent loads and resolves");
  g_tests.check(
      (resolved.count == 2U) &&
          (r::find_authored_parameter(resolved, "u_a") == nullptr) &&
          value_is(r::find_authored_parameter(resolved, "u_b"),
                   r::AuthoredParameterKind::Vec2, Vec4(3.0F, 4.0F, 0, 0)) &&
          value_is(r::find_authored_parameter(resolved, "u_c"),
                   r::AuthoredParameterKind::Float, Vec4(2.0F, 0, 0, 0)),
      "its own values replace the parent's and null drops one");
  r::MaterialParameterValues parentValues{};
  g_tests.check(r::resolve_material_parameter_values(database, g_catalog,
                                                     *parent, &parentValues) &&
                    (parentValues.count == 2U),
                "the parent keeps its own values");

  std::string full = "{\"version\":4,\"parameters\":{";
  for (int i = 0; i < 16; ++i) {
    full +=
        (i == 0 ? "" : ",") + std::string("\"u_p") + std::to_string(i) + "\":1";
  }
  full += "}}";
  const auto fullParent = load(database, "params_full", full.c_str());
  const engine::tests::MaterialRefText fullRef =
      engine::tests::catalog_material(g_catalog, "mat/params_full.json");
  std::snprintf(child, sizeof(child),
                "{\"version\":4,\"parent\":\"%s\",\"parameters\":{\"u_x\":1}}",
                fullRef.text);
  g_messages.clear();
  g_tests.check(fullParent.has_value() &&
                    !load(database, "params_overfull", child).has_value() &&
                    logged("parent chain"),
                "a child whose values and its parent's pass 16 is refused");
}

constexpr std::uint8_t kToon = r::shading_program_id(r::ShadingModel::Toon);
constexpr r::DeviceProgramHandle kToonDeviceProgram{55U};

/// What the device was sent through the toon program's tokens.
struct Sent final {
  Vec4 rimColor = Vec4(-1.0F, -1.0F, -1.0F, -1.0F);
  float rimWidth = -1.0F;
  int uploads = 0;
};
Sent g_sent{};

r::ShaderParam fake_shader_param(r::DeviceProgramHandle program,
                                 const char *name) noexcept {
  if (program != kToonDeviceProgram) {
    return r::ShaderParam{};
  }
  if (std::strcmp(name, "u_rimColor") == 0) {
    return r::ShaderParam{100U};
  }
  return (std::strcmp(name, "u_rimWidth") == 0) ? r::ShaderParam{101U}
                                                : r::ShaderParam{};
}
void fake_vec4(r::ShaderParam param, const float *v) noexcept {
  if (param == r::ShaderParam{100U}) {
    g_sent.rimColor = Vec4(v[0], v[1], v[2], v[3]);
    ++g_sent.uploads;
  }
}
void fake_f32(r::ShaderParam param, float v) noexcept {
  if (param == r::ShaderParam{101U}) {
    g_sent.rimWidth = v;
    ++g_sent.uploads;
  }
}
void fake_i32(r::ShaderParam, int) noexcept {}
void fake_bind_texture(std::uint32_t, r::DeviceTextureHandle) noexcept {}

/// One draw of program `programId` with `material`, through the forward
/// flush's material upload.
void upload(std::uint8_t programId, const r::Material &material) noexcept {
  r::BackendState backend{};
  r::ForwardPrograms programs{};
  programs.shadingPrograms[kToon] = kToonDeviceProgram;
  backend.fallbackTexture2D = r::DeviceTextureHandle{7U};
  r::DrawCommand command{};
  command.sortKey.value =
      (static_cast<std::uint64_t>(programId) & r::kDrawKeyShadingModelMask)
      << r::kDrawKeyShadingModelShift;
  command.material = material;
  r::ForwardDrawBindings bindings{};
  g_sent = Sent{};
  r::upload_forward_material(r::pbr_forward_draw_program(programs), backend,
                             &engine::tests::fake_device(), command, &bindings);
}

void check_binding(r::AssetDatabase *database) noexcept {
  r::ProgramParameterStore &store = r::program_parameter_store();
  const std::array<r::ProgramParameter, 2> toon{{
      {"u_rimColor", r::ProgramParameterType::Vec4, Vec4(1, 1, 1, 1)},
      {"u_rimWidth", r::ProgramParameterType::Float, Vec4(0.5F, 0, 0, 0)},
  }};
  g_tests.check(r::register_program_parameters(store, kToon, toon) ==
                    r::ProgramParametersResult::Registered,
                "the toon program declares a rim colour and width");
  const auto rim = load(database, "params_rim",
                        "{\"version\":4,\"shadingModel\":\"toon\","
                        "\"parameters\":{\"u_rimColor\":[0.2,0.4,0.6,0.8],"
                        "\"u_rimWidth\":[1,2],\"u_glow\":3}}");
  const engine::tests::MaterialRefText rimRef =
      engine::tests::catalog_material(g_catalog, "mat/params_rim.json");
  char child[160] = {};
  std::snprintf(child, sizeof(child), "{\"version\":4,\"parent\":\"%s\"}",
                rimRef.text);
  const auto inherits = load(database, "params_inherits", child);
  g_messages.clear();
  const std::size_t bound =
      r::bind_material_parameters(database, g_catalog, store);
  const r::Material *rimMaterial =
      rim.has_value() ? r::find_material_params(database, *rim) : nullptr;
  const r::Material *childMaterial =
      inherits.has_value() ? r::find_material_params(database, *inherits)
                           : nullptr;
  g_tests.check((bound >= 2U) && (rimMaterial != nullptr) &&
                    (childMaterial != nullptr) &&
                    (rimMaterial->parameters.value != 0U) &&
                    (childMaterial->parameters.value != 0U) &&
                    (childMaterial->parameters != rimMaterial->parameters),
                "a material and the child inheriting its values each get a "
                "block of their own");
  g_tests.check(logged("'u_glow' is not declared") &&
                    logged("'u_rimWidth' is declared by its program as "
                           "another type"),
                "an undeclared value and one of another type are reported");
  if ((rimMaterial == nullptr) || (childMaterial == nullptr)) {
    return;
  }
  upload(kToon, *childMaterial);
  g_tests.check((g_sent.rimColor.x == 0.2F) && (g_sent.rimColor.w == 0.8F) &&
                    (g_sent.rimWidth == 0.5F),
                "a toon draw uploads the document's colour, inherited, and "
                "the declared default for the value left out");
  upload(0U, *childMaterial);
  g_tests.check(g_sent.uploads == 0,
                "a draw of another program uploads none of them");

  r::Material pbr = *rimMaterial;
  pbr.shadingModel = r::ShadingModel::Pbr;
  g_tests.check(
      r::edit_material_asset(database, g_catalog, *rim, pbr,
                             *r::find_material_texture_slots(database, *rim)) &&
          (r::bind_material_parameters(database, g_catalog, store) >= 1U),
      "a material whose program changes is bound again");
  const r::MaterialParameters *block = r::material_parameters(
      store, r::find_material_params(database, *rim)->parameters);
  g_tests.check((block != nullptr) && (block->programId == 0U),
                "into a block for its new program");
  g_tests.check(r::bind_material_parameters(database, g_catalog, store) == 0U,
                "and nothing is bound again while nothing changes");
}

/// The texture handle the fake loader gives every texture it loads.
constexpr r::TextureHandle kLoadedRamp{77U};
int g_loads = 0;
int g_releases = 0;

r::TextureHandle fake_load(const char *, r::TextureColorSpace,
                           void *) noexcept {
  ++g_loads;
  return kLoadedRamp;
}
void fake_release(r::TextureHandle, void *) noexcept { ++g_releases; }

void check_texture_values(r::AssetDatabase *database) noexcept {
  constexpr const char *kRampPath = "assets/textures/ramp.png";
  const engine::tests::MaterialRefText ramp =
      engine::tests::catalog_texture(g_catalog, kRampPath);
  const c::AssetId rampId = c::make_asset_id_from_path(kRampPath);
  char text[256] = {};
  std::snprintf(text, sizeof(text),
                "{\"version\":4,\"shadingModel\":\"unlit\","
                "\"parameters\":{\"u_ramp\":\"%s\"}}",
                ramp.text);
  const auto id = load(database, "params_ramp", text);
  const r::MaterialParameterValues *values =
      id.has_value() ? r::find_material_parameter_values(database, *id)
                     : nullptr;
  const r::AuthoredParameter *value =
      (values != nullptr) ? r::find_authored_parameter(*values, "u_ramp")
                          : nullptr;
  g_tests.check((value != nullptr) &&
                    (value->kind == r::AuthoredParameterKind::Texture) &&
                    (value->texture == rampId),
                "a texture value names its catalogued texture");
  c::AssetId deps[c::AssetMetadata::kMaxDependencies] = {};
  const std::size_t depCount =
      id.has_value() ? c::get_dependencies(g_catalog, *id, deps,
                                           c::AssetMetadata::kMaxDependencies)
                     : 0U;
  g_tests.check((depCount == 1U) && (deps[0] == rampId),
                "and the material depends on that texture");
  const engine::tests::MaterialRefText notTexture =
      engine::tests::catalog_material(g_catalog, "mat/params_ramp.json");
  std::snprintf(text, sizeof(text),
                "{\"version\":4,\"parameters\":{\"u_ramp\":\"%s\"}}",
                notTexture.text);
  g_messages.clear();
  g_tests.check(!load(database, "params_wrong_ref", text).has_value() &&
                    logged("u_ramp names an asset of another type"),
                "a value naming a material rather than a texture is refused");
  if (!id.has_value()) {
    return;
  }

  r::ProgramParameterStore &store = r::program_parameter_store();
  const std::array<r::ProgramParameter, 1> unlit{{
      {"u_ramp", r::ProgramParameterType::Texture, Vec4()},
  }};
  const std::uint8_t unlitId = r::shading_program_id(r::ShadingModel::Unlit);
  static_cast<void>(r::register_program_parameters(store, unlitId, unlit));
  static_cast<void>(r::bind_material_parameters(database, g_catalog, store));
  const auto texture_bound = [&]() noexcept {
    const r::MaterialParameters *block = r::material_parameters(
        store, r::find_material_params(database, *id)->parameters);
    return (block != nullptr) ? block->values[0].texture
                              : r::kInvalidTextureHandle;
  };
  g_tests.check(texture_bound() == r::kInvalidTextureHandle,
                "a texture not loaded yet binds as none");
  g_loads = 0;
  g_tests.check(
      (r::resolve_material_textures(database, g_catalog, &fake_load, nullptr) >=
       1U) &&
          (g_loads == 1) &&
          (r::bind_material_parameters(database, g_catalog, store) >= 1U) &&
          (texture_bound() == kLoadedRamp),
      "the texture resolve loads it, and the material binds it");

  g_releases = 0;
  database->textureReferencesChanged = true;
  static_cast<void>(
      r::release_unreferenced_textures(database, &fake_release, nullptr));
  g_tests.check(
      (g_releases == 0) &&
          (r::texture_asset_state(database, rampId) == c::AssetState::Ready),
      "a texture only a parameter value names is kept");
  static_cast<void>(
      write_file("params_ramp.json",
                 "{\"version\":4,\"shadingModel\":\"unlit\"}") &&
      r::reload_material_asset(database, g_catalog, "mat/params_ramp.json")
          .has_value());
  static_cast<void>(
      r::release_unreferenced_textures(database, &fake_release, nullptr));
  g_tests.check(
      (g_releases == 1) &&
          (r::texture_asset_state(database, rampId) != c::AssetState::Ready),
      "and released once no value names it");
}

void check_save_keeps_parameters(r::AssetDatabase *database) noexcept {
  const auto id = load(database, "params_saved",
                       "{\"version\":4,\"parameters\":{\"u_rimWidth\":0.25}}");
  const r::Material *params =
      id.has_value() ? r::find_material_params(database, *id) : nullptr;
  g_tests.check(
      (params != nullptr) &&
          r::save_material_asset(g_catalog, "mat/params_saved.json", *params,
                                 *r::find_material_texture_slots(database, *id),
                                 r::MaterialParent{}) &&
          r::reload_material_asset(database, g_catalog, "mat/params_saved.json")
              .has_value(),
      "a material with parameters saves and reloads");
  const r::MaterialParameterValues *values =
      id.has_value() ? r::find_material_parameter_values(database, *id)
                     : nullptr;
  g_tests.check((values != nullptr) &&
                    value_is(r::find_authored_parameter(*values, "u_rimWidth"),
                             r::AuthoredParameterKind::Float,
                             Vec4(0.25F, 0, 0, 0)),
                "and keeps its parameters");
}

/// The text of the file at `path`, or empty.
std::string read_text(const char *path) noexcept {
  FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path, "rb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path, "rb");
#endif
  std::string text;
  if (file == nullptr) {
    return text;
  }
  char chunk[512] = {};
  std::size_t read = 0U;
  while ((read = std::fread(chunk, 1U, sizeof(chunk), file)) > 0U) {
    text.append(chunk, read);
  }
  std::fclose(file);
  return text;
}

/// The values an editor would hand the writer: authored out of name order.
r::MaterialParameterValues unsorted_values() noexcept {
  r::MaterialParameterValues values{};
  const auto put = [&values](const char *name, r::AuthoredParameterKind kind,
                             Vec4 value) noexcept {
    r::AuthoredParameter parameter{};
    std::snprintf(parameter.name.data(), parameter.name.size(), "%s", name);
    parameter.kind = kind;
    parameter.value = value;
    static_cast<void>(r::put_authored_parameter(values, parameter));
  };
  put("u_z", r::AuthoredParameterKind::Float, Vec4(2.0F, 0, 0, 0));
  put("u_a", r::AuthoredParameterKind::Vec3, Vec4(1.0F, 2.0F, 3.0F, 0));
  put("u_m", r::AuthoredParameterKind::Vec2, Vec4(0.5F, 0.25F, 0, 0));
  return values;
}

void check_save_writes_parameters(r::AssetDatabase *database) noexcept {
  const auto id = load(database, "params_written",
                       "{\"version\":4,\"parameters\":{\"u_b\":1}}");
  const r::Material *params =
      id.has_value() ? r::find_material_params(database, *id) : nullptr;
  const r::MaterialParameterValues values = unsorted_values();
  const auto save = [&](const r::MaterialParameterValues &written) noexcept {
    return (params != nullptr) &&
           r::save_material_asset(
               g_catalog, "mat/params_written.json", *params,
               *r::find_material_texture_slots(database, *id),
               r::MaterialParent{}, &written) &&
           r::reload_material_asset(database, g_catalog,
                                    "mat/params_written.json")
               .has_value();
  };
  g_tests.check(save(values), "a material saves the values it is given");
  const std::string text = read_text("params_written.json");
  const std::size_t a = text.find("\"u_a\"");
  const std::size_t m = text.find("\"u_m\"");
  const std::size_t z = text.find("\"u_z\"");
  g_tests.check((a != std::string::npos) && (a < m) && (m < z) &&
                    (z != std::string::npos),
                "by name, whatever order they were authored in");
  g_tests.check(text.find("u_b") == std::string::npos,
                "in place of the values its file held");
  const r::MaterialParameterValues *reloaded =
      id.has_value() ? r::find_material_parameter_values(database, *id)
                     : nullptr;
  g_tests.check(
      (reloaded != nullptr) && (reloaded->count == 3U) &&
          value_is(r::find_authored_parameter(*reloaded, "u_a"),
                   r::AuthoredParameterKind::Vec3, Vec4(1.0F, 2.0F, 3.0F, 0)) &&
          value_is(r::find_authored_parameter(*reloaded, "u_m"),
                   r::AuthoredParameterKind::Vec2, Vec4(0.5F, 0.25F, 0, 0)) &&
          value_is(r::find_authored_parameter(*reloaded, "u_z"),
                   r::AuthoredParameterKind::Float, Vec4(2.0F, 0, 0, 0)),
      "and reads each back as written");
  const std::string first = text;
  g_tests.check(save(*reloaded) && (read_text("params_written.json") == first),
                "and saves them again byte for byte");
  g_tests.check(save(r::MaterialParameterValues{}) &&
                    (read_text("params_written.json").find("parameters") ==
                     std::string::npos),
                "and an empty set removes them");
}

} // namespace

int main() {
  static_cast<void>(engine::core::initialize_logging());
  if (!engine::core::log_register_sink(&capture, nullptr)) {
    return 2;
  }
  std::unique_ptr<c::AssetCatalog> catalog(new (std::nothrow)
                                               c::AssetCatalog());
  std::unique_ptr<r::AssetDatabase> database(new (std::nothrow)
                                                 r::AssetDatabase());
  if ((catalog == nullptr) || (database == nullptr) ||
      !engine::core::initialize_vfs() || !engine::core::mount("mat", ".")) {
    return 3;
  }
  g_catalog = catalog.get();
  engine::tests::reset_fake_device();
  r::RenderDevice &device = engine::tests::fake_device();
  device.shader_param = &fake_shader_param;
  device.set_param_vec4 = &fake_vec4;
  device.set_param_f32 = &fake_f32;
  device.set_param_i32 = &fake_i32;
  device.bind_texture_slot = &fake_bind_texture;

  check_read(database.get());
  check_refusals(database.get());
  check_inheritance(database.get());
  check_binding(database.get());
  check_texture_values(database.get());
  check_save_keeps_parameters(database.get());
  check_save_writes_parameters(database.get());

  for (const std::string &path : g_written) {
    static_cast<void>(std::remove(path.c_str()));
  }
  engine::core::shutdown_vfs();
  engine::core::log_unregister_sink(&capture, nullptr);
  engine::core::shutdown_logging();
  return g_tests.finish("material_parameters");
}

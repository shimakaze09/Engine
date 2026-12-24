// Verifies that the stages the engine's passes ask the shader system for are
// the stages its cook manifest (engine_assets/shaders/bgfx/shaders.manifest)
// lists, on each kind of device. The backend and every row of the frame pass
// table build, as before a run's first view, over a stand-in for each cooked
// stage that holds the stage's own name. The device is the null one, claiming
// what the kind under test has: it links whatever it is given and notes the
// names.
//
// - Every stage asked for is cooked. One that is not is an Error, and its
//   program does not load.
// - A web page is asked for nothing its profile leaves out: no compute stage
//   and no draw stage that reads storage buffers. The shadow pass asked for
//   two of those on every device.
// - Every stage that is cooked is linked on some device. One that no device
//   links costs its compiles, and its room in every game, for nothing.

#include "command_buffer_context.h"
#include "frame_pass.h"
#include "render_device_bgfx_context.h"

#include "engine/core/cvar.h"
#include "engine/core/diagnostic.h"
#include "engine/core/json.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"

#include "../test_harness.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <system_error>
#include <vector>

namespace {

namespace core = engine::core;
namespace er = engine::renderer;
namespace fs = std::filesystem;

engine::tests::TestContext g_tests{};

constexpr const char *kFolder = "shader_requests_root";
constexpr const char *kMount = "requested";

/// One stage the manifest has cooked, in one variant.
struct Stage final {
  /// What its file's name starts with: the output and the variant's key.
  std::string name;
  /// Whether only an API with a compute stage has it.
  bool needsCompute = false;
};

/// A kind of device: what it claims, and the profile it is cooked for.
struct DeviceKind final {
  const char *name = nullptr;
  const char *(*profile)() noexcept = nullptr;
  std::uint16_t samplers = 16U;
  /// Compute and indirect draws, which come together.
  bool compute = true;
  /// The rows of the frame's table it does without, one after another.
  const char *without = "";
};

const char *spirv_profile() noexcept { return "spirv"; }
const char *essl_profile() noexcept { return "essl"; }

constexpr DeviceKind kDesktop{"a desktop device", &spirv_profile, 32U, true,
                              ""};
constexpr DeviceKind kFewSamplers{"a device with few samplers", &spirv_profile,
                                  8U, true, "g-buffer,deferred path,"};
constexpr DeviceKind kWebPage{"a web page", &essl_profile, 16U, false,
                              "instance sets,"};

/// The names of the stages linked so far, over every device.
std::set<std::string> g_linked;
std::uint32_t g_programs = 0U;
/// Programs linked without the uniform table a stage's sibling holds.
std::size_t g_withoutTable = 0U;
std::vector<std::string> g_errors;

void keep_error(const core::Diagnostic &diagnostic, void *) noexcept {
  if (diagnostic.level == core::LogLevel::Error) {
    g_errors.emplace_back(diagnostic.message);
  }
}

void note(const void *stage, std::ptrdiff_t size) {
  g_linked.emplace(static_cast<const char *>(stage),
                   static_cast<std::size_t>(size));
}

er::DeviceProgramHandle link(const void *vertex, std::ptrdiff_t vertexSize,
                             const void *fragment,
                             std::ptrdiff_t fragmentSize) noexcept {
  note(vertex, vertexSize);
  note(fragment, fragmentSize);
  return er::DeviceProgramHandle{++g_programs};
}

er::DeviceProgramHandle
link_with_tables(const void *vertex, std::ptrdiff_t vertexSize,
                 const void *fragment, std::ptrdiff_t fragmentSize,
                 const void *vertexTable, std::ptrdiff_t,
                 const void *fragmentTable, std::ptrdiff_t) noexcept {
  if ((vertexTable == nullptr) || (fragmentTable == nullptr)) {
    ++g_withoutTable;
  }
  return link(vertex, vertexSize, fragment, fragmentSize);
}

er::DeviceProgramHandle link_compute(const void *stage, std::ptrdiff_t size,
                                     const void *, std::ptrdiff_t) noexcept {
  note(stage, size);
  return er::DeviceProgramHandle{++g_programs};
}

/// The key a cooked file names `variant`, a list of defines, by.
std::string variant_key(const core::JsonParser &parser,
                        const core::JsonValue &variant) {
  std::vector<std::string> defines;
  for (std::size_t i = 0U; i < parser.array_size(variant); ++i) {
    core::JsonValue define{};
    char name[64] = {};
    if (parser.get_array_element(variant, i, &define) &&
        parser.copy_string_strict(define, name, sizeof(name))) {
      defines.emplace_back(name);
    }
  }
  std::sort(defines.begin(), defines.end());
  std::string key;
  for (const std::string &define : defines) {
    key += (key.empty() ? "" : "-") + define;
  }
  return key.empty() ? "default" : key;
}

/// Adds the stages one entry of the manifest lists, one for each variant.
void add_stages(const core::JsonParser &parser, const core::JsonValue &entry,
                std::vector<Stage> *stages) {
  core::JsonValue field{};
  char output[128] = {};
  char type[32] = {};
  bool storage = false;
  const bool named = parser.get_object_field(entry, "output", &field) &&
                     parser.copy_string_strict(field, output, sizeof(output)) &&
                     parser.get_object_field(entry, "type", &field) &&
                     parser.copy_string_strict(field, type, sizeof(type));
  if (parser.get_object_field(entry, "storage", &field)) {
    static_cast<void>(parser.as_bool(field, &storage));
  }
  if (!named || !parser.get_object_field(entry, "variants", &field)) {
    return;
  }
  for (std::size_t i = 0U; i < parser.array_size(field); ++i) {
    core::JsonValue variant{};
    if (parser.get_array_element(field, i, &variant)) {
      stages->push_back(
          Stage{std::string(output) + "." + variant_key(parser, variant),
                storage || (std::strcmp(type, "compute") == 0)});
    }
  }
}

/// Every stage the engine's manifest has cooked.
std::vector<Stage> manifest_stages() {
  std::ifstream file(ENGINE_TEST_SHADER_MANIFEST, std::ios::binary);
  const std::string text((std::istreambuf_iterator<char>(file)),
                         std::istreambuf_iterator<char>());
  const auto parser = std::make_unique<core::JsonParser>();
  std::vector<Stage> stages;
  core::JsonValue shaders{};
  if (!parser->parse(text.data(), text.size()) ||
      !parser->get_object_field(*parser->root(), "shaders", &shaders)) {
    return stages;
  }
  for (std::size_t i = 0U; i < parser->array_size(shaders); ++i) {
    core::JsonValue entry{};
    if (parser->get_array_element(shaders, i, &entry)) {
      add_stages(*parser, entry, &stages);
    }
  }
  return stages;
}

/// Writes what a cook for `profile` leaves: each stage, or only those that
/// need no compute, as a file that holds the stage's name.
bool cook(const std::vector<Stage> &stages, const char *profile, bool compute) {
  const fs::path folder = fs::path(kFolder) / "bgfx" / "cooked";
  std::error_code ec{};
  fs::create_directories(folder, ec);
  bool ok = !ec;
  for (const Stage &stage : stages) {
    if (stage.needsCompute && !compute) {
      continue;
    }
    std::ofstream out(folder / (stage.name + "." + profile + ".bin"),
                      std::ios::binary | std::ios::trunc);
    out << stage.name;
    out.close();
    ok = ok && out.good();
  }
  return ok;
}

/// Opens the null device as one of `kind`.
bool open_device(const DeviceKind &kind) {
  if (!er::initialize_render_device()) {
    return false;
  }
  er::RenderDevice &device = er::bgfx_backend::device_context().device;
  device.caps.maxTextureSamplers = kind.samplers;
  device.caps.compute = kind.compute;
  device.caps.drawIndirect = kind.compute;
  device.cooked_program_profile = kind.profile;
  device.create_program_binary = &link;
  device.create_program_binary_introspected = &link_with_tables;
  device.create_compute_program_binary = &link_compute;
  return true;
}

/// The rows of the frame's table that did not build, one after another.
std::string rows_missing(const er::FramePassSet &set) {
  std::string missing;
  for (std::size_t i = 0U; i < set.passes.size(); ++i) {
    if (!set.available[i]) {
      missing += std::string(set.passes[i].name) + ",";
    }
  }
  return missing;
}

/// Builds all the engine draws a view with on a device of `kind`, and checks
/// that nothing it asked for was missing.
void check_device(const DeviceKind &kind, const std::vector<Stage> &stages) {
  std::error_code ec{};
  fs::remove_all(kFolder, ec);
  // Every profile's cook writes the spirv one beside it, for its tables.
  const bool cooked =
      cook(stages, "spirv", true) && cook(stages, kind.profile(), kind.compute);
  g_errors.clear();
  g_withoutTable = 0U;
  std::printf("on %s\n", kind.name);
  er::initialize_renderer();
  g_tests.check(cooked && open_device(kind) && er::initialize_backend(),
                "the renderer starts over the manifest's stages");
  er::FramePassSet &rows = er::backend_state().framePasses;
  g_tests.check(er::prepare_frame_pass_set(rows, er::engine_frame_passes(),
                                           er::render_device()) &&
                    (rows_missing(rows) == kind.without),
                "every row builds that such a device can draw");
  g_tests.check(g_errors.empty() && (g_withoutTable == 0U),
                "every stage a pass asks for is cooked for its device");
  for (const std::string &error : g_errors) {
    std::fprintf(stderr, "  %s: %s\n", kind.name, error.c_str());
  }
  er::shutdown_renderer();
}

/// Checks that some device linked each stage.
void check_every_stage_is_used(const std::vector<Stage> &stages) {
  bool used = true;
  for (const Stage &stage : stages) {
    if (!g_linked.contains(stage.name)) {
      std::fprintf(stderr, "  no device links %s\n", stage.name.c_str());
      used = false;
    }
  }
  g_tests.check(used, "every stage that is cooked is linked on some device");
}

} // namespace

/// Runs this executable or test program.
int main() {
  std::error_code ec{};
  fs::create_directories(kFolder, ec);
  if (ec || !core::initialize_logging() || !core::initialize_cvars() ||
      !core::initialize_vfs() || !core::mount(kMount, kFolder) ||
      !core::log_register_diagnostic_sink(&keep_error, nullptr)) {
    std::fprintf(stderr, "FAIL: the engine's core did not start\n");
    return 1;
  }
  static_cast<void>(core::cvar_register_bool(
      "r_null_device", true, "Use the null render device (headless)"));
  static_cast<void>(core::cvar_set_bool("r_null_device", true));
  static_cast<void>(er::set_shader_root_path(kMount));

  const std::vector<Stage> stages = manifest_stages();
  g_tests.check(!stages.empty(), "the engine's shader manifest reads");
  for (const DeviceKind &kind : {kDesktop, kFewSamplers, kWebPage}) {
    check_device(kind, stages);
  }
  check_every_stage_is_used(stages);

  fs::remove_all(kFolder, ec);
  core::log_unregister_diagnostic_sink(&keep_error, nullptr);
  core::shutdown_vfs();
  core::shutdown_cvars();
  core::shutdown_logging();
  return g_tests.finish("shader_requests");
}

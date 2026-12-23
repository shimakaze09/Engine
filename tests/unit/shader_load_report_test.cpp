// What the shader system says when a program's first load links nothing:
// the stage with no cooked binary, by the path it was looked for at, and
// what cooks that stage, which for a project's surface is the editor's
// Reimport or asset_packer and for an engine shader the build's cook.
// Binaries the device was given and would not link are not called missing,
// and neither is a compute stage on a device that has none. Each error's
// record names the source it is about. Whether a source is cooked at all is
// answered without an error. The fake device reads the spirv profile, and
// links whatever it is given until it is told to refuse.

#include "engine/core/diagnostic.h"
#include "engine/core/logging.h"
#include "engine/core/vfs.h"
#include "engine/renderer/render_device.h"
#include "engine/renderer/shader_system.h"

#include "../fake_render_device.h"
#include "../test_harness.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace {

namespace er = engine::renderer;
namespace fs = std::filesystem;

engine::tests::TestContext g_tests{};

constexpr const char *kProject = "shader_load_report_project";
constexpr const char *kVertex = "assets/pass.vert";
constexpr const char *kFragment = "assets/pass.frag";
constexpr const char *kCompute = "assets/cull.cs";
constexpr const char *kSurface = "assets/fx/glow.surface";

/// The last Error logged, and how many there were.
engine::core::Diagnostic g_error{};
std::uint32_t g_errors = 0U;

void keep_error(const engine::core::Diagnostic &diagnostic, void *) noexcept {
  if (diagnostic.level == engine::core::LogLevel::Error) {
    g_error = diagnostic;
    ++g_errors;
  }
}

const char *spirv_profile() noexcept { return "spirv"; }
const char *dx11_profile() noexcept { return "dx11"; }

/// Starts a check with no project files, no program and no error kept.
bool start_clean() {
  er::shutdown_shader_system();
  std::error_code ec{};
  fs::remove_all(kProject, ec);
  fs::create_directories(kProject, ec);
  engine::tests::reset_fake_device();
  er::RenderDevice &device = engine::tests::fake_device();
  device.caps.cookedPrograms = true;
  device.caps.compute = true;
  device.cooked_program_profile = &spirv_profile;
  device.create_program_binary = &engine::tests::fake::create_program_binary;
  device.create_compute_program_binary =
      [](const void *, std::ptrdiff_t, const void *, std::ptrdiff_t) noexcept {
        return er::kInvalidDeviceProgram;
      };
  device.destroy_program = &engine::tests::fake::destroy_program;
  g_error = engine::core::Diagnostic{};
  g_errors = 0U;
  return !ec && er::initialize_shader_system();
}

/// Writes the default cooked binary of the source at virtual path `source`.
bool cook(const char *source) {
  char base[256] = {};
  if (!er::cooked_shader_base_path(source, base, sizeof(base))) {
    return false;
  }
  // The virtual path's "assets/" is the project's folder.
  const fs::path file =
      fs::path(kProject) /
      (std::string(base).substr(std::strlen("assets/")) + ".default.spirv.bin");
  std::error_code ec{};
  fs::create_directories(file.parent_path(), ec);
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out << "cooked";
  out.close();
  return !ec && out.good();
}

/// Loads the PBR_FULL variant of the vertex stage with `fragment`.
bool loads(const char *fragment) {
  const er::ShaderDefine full{"PBR_FULL", "1"};
  er::ShaderVariantDesc desc{};
  desc.vertPath = kVertex;
  desc.fragPath = fragment;
  desc.defines = &full;
  desc.defineCount = 1U;
  return er::load_shader_variant(desc) != er::kInvalidShaderProgram;
}

/// Whether the one error since the check began says `what`.
bool said(const char *what) {
  return (g_errors == 1U) && (std::strstr(g_error.message, what) != nullptr);
}

/// Whether that error's record is about the source at `path`.
bool about(const char *path) { return std::strcmp(g_error.path, path) == 0; }

void check_uncooked_surface() {
  g_tests.check(start_clean() && cook(kVertex), "cook the vertex stage alone");
  g_tests.check(!loads(kSurface) && about(kSurface) &&
                    said("assets/fx/bgfx/cooked/glow.surface.PBR_FULL."
                         "spirv.bin") &&
                    !said("cooked/pass.vert"),
                "a surface that was never cooked is what the error names");
  g_tests.check(said("Reimport") && said("asset_packer") &&
                    !said("bgfx_shader_cook"),
                "with what cooks a surface, not the engine's shader cook");
}

void check_uncooked_engine_stage() {
  g_tests.check(start_clean(), "start with nothing cooked");
  g_tests.check(!loads(kFragment) && about(kVertex) &&
                    said("assets/bgfx/cooked/pass.vert.PBR_FULL.spirv.bin") &&
                    said("bgfx_shader_cook") && !said("Reimport"),
                "the first stage with no cook is named, with the build's cook");
  g_tests.check(start_clean() && cook(kVertex), "cook the vertex stage");
  g_tests.check(!loads(kFragment) && about(kFragment) &&
                    said("assets/bgfx/cooked/pass.frag.PBR_FULL.spirv.bin") &&
                    !said("cooked/pass.vert"),
                "then the second, once the first is cooked");
}

void check_refused_binaries() {
  g_tests.check(start_clean() && cook(kVertex) && cook(kSurface),
                "cook both stages");
  engine::tests::fake_log().failKinds =
      engine::tests::fake_kind_bit(engine::tests::FakeKind::Program);
  g_tests.check(!loads(kSurface) && said("did not link") && said("spirv") &&
                    !said("looked for"),
                "binaries the device refused are not called missing");
}

void check_compute() {
  g_tests.check(start_clean(), "start with nothing cooked");
  g_tests.check(
      (er::load_compute_program(kCompute) == er::kInvalidShaderProgram) &&
          about(kCompute) &&
          said("assets/bgfx/cooked/cull.cs.default.spirv.bin"),
      "a compute stage with no cook is named");
  g_tests.check(start_clean() && cook(kCompute), "cook the compute stage");
  engine::tests::fake_device().caps.compute = false;
  g_tests.check(
      (er::load_compute_program(kCompute) == er::kInvalidShaderProgram) &&
          said("no compute") && !said("looked for"),
      "a device with no compute stage is why, not a missing file");
}

void check_is_cooked() {
  g_tests.check(start_clean(), "start with nothing cooked");
  g_tests.check(!er::shader_is_cooked(kVertex), "an uncooked source is not");
  g_tests.check(cook(kVertex) && er::shader_is_cooked(kVertex) &&
                    !er::shader_is_cooked(kFragment),
                "a cooked one is, and says nothing of another");
  er::RenderDevice &device = engine::tests::fake_device();
  device.cooked_program_profile = &dx11_profile;
  g_tests.check(!er::shader_is_cooked(kVertex),
                "a cook for another profile is none for this device");
  device.cooked_program_profile = nullptr;
  g_tests.check(!er::shader_is_cooked(kVertex) &&
                    !er::shader_is_cooked(nullptr),
                "nor is one for a device that names no profile, or no source");
  g_tests.check(g_errors == 0U, "asking logs no error");
}

} // namespace

int main() {
  if (!engine::core::initialize_logging() || !engine::core::initialize_vfs() ||
      !engine::core::mount("assets", kProject) ||
      !engine::core::log_register_diagnostic_sink(&keep_error, nullptr)) {
    return 1;
  }
  check_uncooked_surface();
  check_uncooked_engine_stage();
  check_refused_binaries();
  check_compute();
  check_is_cooked();

  er::shutdown_shader_system();
  engine::core::log_unregister_diagnostic_sink(&keep_error, nullptr);
  engine::core::shutdown_vfs();
  engine::core::shutdown_logging();
  std::error_code ec{};
  fs::remove_all(kProject, ec);
  return g_tests.finish("shader_load_report");
}

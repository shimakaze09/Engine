// Keeps the frame pass set's required rows required: a shader root holding
// every cooked program but the tonemap's, or but the forward path's
// physically-based program, builds the rest of the backend, and the
// renderer then reports that it draws no scene, naming the row's program
// and the folder it was read from, as it did when those programs loaded
// with the backend's core. The report is clear before the backend tries
// and after shutdown. Skipped where no render device runs cooked programs.

#include "../asset_root.h"
#include "engine/core/vfs.h"
#include "engine/engine.h"
#include "engine/renderer/command_buffer.h"
#include "engine/renderer/render_device.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

namespace {

namespace fs = std::filesystem;

/// The shader root the test writes in the project's folder, mounted under
/// the same name for the renderer to read.
constexpr const char *kShaderRoot = "tonemap_required_shaders";

/// A required row, by the cooked binaries left out of the shader root and
/// the words the report names its program by.
struct RequiredRow final {
  const char *binaryPrefix = nullptr;
  const char *program = nullptr;
};

/// Copies the engine's cooked programs into kShaderRoot, leaving out every
/// cooked binary whose name starts with `left`. False when the engine's
/// cooked folder is missing or a copy fails.
bool write_shader_root_without(const char *left) noexcept {
  fs::path workspace;
  if (!engine::tests::find_workspace_root(&workspace)) {
    return false;
  }
  const fs::path source =
      workspace / "engine_assets" / "shaders" / "bgfx" / "cooked";
  const fs::path target = fs::path(kShaderRoot) / "bgfx" / "cooked";
  std::error_code ec{};
  fs::remove_all(kShaderRoot, ec);
  if (!fs::is_directory(source, ec) || !fs::create_directories(target, ec)) {
    return false;
  }
  int copied = 0;
  for (const fs::directory_entry &entry : fs::directory_iterator(source, ec)) {
    const std::string name = entry.path().filename().string();
    if (!entry.is_regular_file(ec) || (name.rfind(left, 0) == 0)) {
      continue;
    }
    if (!fs::copy_file(entry.path(), target / name, ec)) {
      return false;
    }
    ++copied;
  }
  return !ec && (copied > 0);
}

/// Whether `failure` names `program` and the folder it was read from.
bool names_program(const char *failure, const char *program) noexcept {
  return (failure != nullptr) && (std::strstr(failure, program) != nullptr) &&
         (std::strstr(failure, "tonemap_required_shaders/bgfx/cooked") !=
          nullptr);
}

/// Boots on the copied root, runs three frames and checks the report.
int run_without(const RequiredRow &row) noexcept {
  engine::EngineConfig config{};
  config.shaderRootPath = kShaderRoot;
  if (!engine::bootstrap(config)) {
    std::fprintf(stderr, "FAIL: bootstrap refused\n");
    return 3;
  }
  std::error_code ec{};
  const std::string root = fs::absolute(kShaderRoot, ec).string();
  if (ec || !engine::core::mount(kShaderRoot, root.c_str())) {
    engine::shutdown();
    std::fprintf(stderr, "FAIL: could not mount the copied shader root\n");
    return 7;
  }
  const engine::renderer::RenderDevice *device =
      engine::renderer::render_device();
  if ((device == nullptr) || !device->caps.cookedPrograms) {
    engine::shutdown();
    std::printf("SKIPPED: no render device with cooked programs\n");
    return 0;
  }
  if (engine::renderer::scene_rendering_failure() != nullptr) {
    engine::shutdown();
    std::fprintf(stderr, "FAIL: a failure is reported before the backend "
                         "has tried to build\n");
    return 4;
  }
  static_cast<void>(engine::run(3U));
  const char *failure = engine::renderer::scene_rendering_failure();
  std::printf("scene rendering failure: %s\n",
              (failure != nullptr) ? failure : "(none)");
  const bool named = names_program(failure, row.program);
  engine::shutdown();
  if (!named) {
    std::fprintf(stderr,
                 "FAIL: a renderer without its %s does not report that it "
                 "draws no scene, naming the program and its folder\n",
                 row.program);
    return 5;
  }
  if (engine::renderer::scene_rendering_failure() != nullptr) {
    std::fprintf(stderr, "FAIL: shutdown leaves the failure reported\n");
    return 6;
  }
  return 0;
}

} // namespace

/// Runs this executable or test program.
int main() {
  if (!engine::tests::enter_asset_root()) {
    std::fprintf(stderr, "FAIL: bundled assets not found\n");
    return 1;
  }
  const RequiredRow rows[] = {
      {"tonemap.frag.", "tonemap shader program"},
      // Every shading model's program is a variant of this one source.
      {"pbr.frag.", "forward path shader program"}};
  for (const RequiredRow &row : rows) {
    if (!write_shader_root_without(row.binaryPrefix)) {
      std::fprintf(stderr, "FAIL: could not copy the cooked programs\n");
      return 2;
    }
    const int result = run_without(row);
    std::error_code ec{};
    fs::remove_all(kShaderRoot, ec);
    if (result != 0) {
      return result;
    }
    std::printf("a renderer without its %s reports why it draws no scene\n",
                row.program);
  }
  return 0;
}

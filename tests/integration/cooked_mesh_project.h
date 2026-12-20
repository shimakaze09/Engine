// Declares what the integration tests that cook a mesh in a project share:
// a project holding one glTF prop copied from the samples, the mesh scale
// authored in its sidecar, a file's write time moved on, and frames run
// until a condition holds. Each wait is a bounded harness timeout; no
// elapsed time is asserted.

#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <thread>

#include "engine/content/asset_sidecar.h"
#include "engine/core/engine_stats.h"
#include "engine/runtime/engine_pipeline.h"

namespace engine::tests {

/// The file `name` in `project`'s props folder.
inline std::filesystem::path prop_file(const char *project, const char *name) {
  return std::filesystem::path(project) / "props" / name;
}

/// Writes `project` afresh holding the glTF `sourceGltf` and its buffer as
/// props/prop.gltf and props/prop.bin.
inline bool write_prop_project(const char *project, const char *sourceGltf) {
  namespace fs = std::filesystem;
  std::error_code ec{};
  fs::remove_all(project, ec);
  fs::create_directories(fs::path(project) / "props", ec);
  const fs::path source(sourceGltf);
  fs::path buffer = source;
  buffer.replace_extension(".bin");
  std::ifstream in(source, std::ios::binary);
  std::string text((std::istreambuf_iterator<char>(in)),
                   std::istreambuf_iterator<char>());
  const std::string oldBin = buffer.filename().string();
  for (std::size_t at = text.find(oldBin); at != std::string::npos;
       at = text.find(oldBin, at)) {
    text.replace(at, oldBin.size(), "prop.bin");
  }
  std::ofstream out(prop_file(project, "prop.gltf"), std::ios::binary);
  out << text;
  out.close();
  fs::copy_file(buffer, prop_file(project, "prop.bin"),
                fs::copy_options::overwrite_existing, ec);
  return !ec && out.good();
}

/// Sets the mesh scale factor in props/prop.gltf's sidecar, which must
/// already give it an identity.
inline bool author_prop_scale(const char *project, float scale) {
  const std::string source = prop_file(project, "prop.gltf").string();
  engine::content::AssetSidecar sidecar{};
  if (engine::content::read_asset_sidecar(source.c_str(), &sidecar) !=
      engine::content::SidecarReadResult::Ok) {
    return false;
  }
  sidecar.hasMeshImport = true;
  sidecar.meshImport.scaleFactor = scale;
  return engine::content::write_asset_sidecar(source.c_str(), sidecar);
}

/// Moves props/`name`'s write time a whole second on, so a change is
/// visible however coarse the filesystem's clock.
inline bool bump_prop_file(const char *project, const char *name) {
  std::error_code ec{};
  const std::filesystem::path path = prop_file(project, name);
  const auto before = std::filesystem::last_write_time(path, ec);
  std::filesystem::last_write_time(path, before + std::chrono::seconds(1), ec);
  return !ec;
}

/// Runs frames, calling `each` before each one, until `done` holds after a
/// frame or the harness timeout passes.
template <typename Each, typename Done>
bool run_frames_until(engine::EnginePipeline &pipeline, Each each, Done done) {
  // wall-clock: harness-timeout
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(60);
  // wall-clock: harness-timeout
  while (std::chrono::steady_clock::now() < deadline) {
    each();
    if (!pipeline.execute_frame()) {
      return false;
    }
    if (done()) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}

/// Runs frames until `done` holds after one, or the harness timeout.
template <typename Done>
bool run_frames_until(engine::EnginePipeline &pipeline, Done done) {
  return run_frames_until(pipeline, []() {}, done);
}

/// Runs frames until the hot-reload stage has polled several times since
/// the call, each poll sweeping every mesh a small project loads.
inline bool run_poll_sweeps(engine::EnginePipeline &pipeline) {
  std::uint32_t polls = 0U;
  return run_frames_until(pipeline, [&polls]() {
    polls += engine::core::get_engine_stats().hotReloadPolls;
    return polls > 4U;
  });
}

} // namespace engine::tests

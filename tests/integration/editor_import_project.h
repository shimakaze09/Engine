// Declares what the suites of the editor's imports share (#1637): a project
// that files are copied into as a file manager does, what the editor knows of
// them, and the engine run on it headless, with the editor's asset work done
// once a frame as its frame does it. The editor's clock is the suite's own, a
// quarter of a second a frame, so no elapsed time is asserted.

#pragma once

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <new>
#include <string>
#include <system_error>
#include <vector>

#include "editor_asset_index.h"
#include "editor_asset_refresh.h"
#include "editor_session.h"
#include "engine/content/asset_identity.h"
#include "engine/content/asset_sidecar.h"
#include "engine/core/console.h"
#include "engine/core/logging.h"
#include "engine/core/project_data.h"
#include "engine/editor/editor.h"
#include "engine/engine.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/engine_pipeline.h"
#include "engine/runtime/loading_progress.h"
#include "engine/runtime/world.h"

#include "../asset_root.h"
#include "../test_harness.h"
#include "cooked_mesh_project.h"

#ifndef ENGINE_TEST_PROPS
#error "ENGINE_TEST_PROPS names the folder of the sample's props"
#endif

namespace engine::tests::import_project {

namespace fs = std::filesystem;
using engine::editor::editor_session;
using engine::editor::PlayState;

inline TestContext g_tests{};
/// The project's folder, one of its own for each suite.
inline const char *g_project = "";
/// The editor's clock, moved on by the frames the test runs.
inline std::uint64_t g_nowNs = 1U;

inline bool bridge_is_playing() noexcept { return false; }
inline bool bridge_is_paused() noexcept { return false; }

/// What the editor's loading screen does for the project's assets.
inline void
bridge_present_loading(engine::runtime::LoadingStage stage) noexcept {
  if (stage == engine::runtime::LoadingStage::Assets) {
    engine::editor::note_assets_before_opening();
  }
}

inline fs::path in_project(const char *relative) {
  return fs::path(g_project) / relative;
}

inline bool exists(const char *relative) {
  std::error_code ec{};
  return fs::exists(in_project(relative), ec);
}

inline std::string read_bytes(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

inline bool write_bytes(const char *relative, const std::string &bytes) {
  std::error_code ec{};
  fs::create_directories(in_project(relative).parent_path(), ec);
  std::ofstream out(in_project(relative), std::ios::binary | std::ios::trunc);
  out << bytes;
  out.close();
  return out.good();
}

/// Copies the sample's coin into the project as `base`.gltf, which reads
/// `base`.bin beside it.
inline bool copy_gltf(const std::string &base) {
  std::string text = read_bytes(fs::path(ENGINE_TEST_PROPS) / "coin.gltf");
  const std::string buffer = fs::path(base + ".bin").filename().string();
  for (std::size_t at = text.find("coin.bin"); at != std::string::npos;
       at = text.find("coin.bin", at + buffer.size())) {
    text.replace(at, std::strlen("coin.bin"), buffer);
  }
  return write_bytes((base + ".gltf").c_str(), text);
}

/// Copies the coin's buffer into the project as `base`.bin.
inline bool copy_buffer(const std::string &base) {
  return write_bytes((base + ".bin").c_str(),
                     read_bytes(fs::path(ENGINE_TEST_PROPS) / "coin.bin"));
}

/// Copies both, as an author copies a model there.
inline bool copy_model(const std::string &base) {
  return copy_buffer(base) && copy_gltf(base);
}

/// Copies a picture into the project as `relative`.
inline bool copy_picture(const char *relative) {
  return write_bytes(relative, read_bytes(fs::path(ENGINE_TEST_PROPS) /
                                          ".thumbnails" / "coin.mesh.png"));
}

/// The identity in the sidecar of the project's file at `relative`; nil
/// without one.
inline engine::core::AssetGuid guid_of(const char *relative) {
  engine::content::AssetSidecar sidecar{};
  return (engine::content::read_asset_sidecar(
              in_project(relative).string().c_str(), &sidecar) ==
          engine::content::SidecarReadResult::Ok)
             ? sidecar.guid
             : engine::core::AssetGuid{};
}

/// Whether the catalog has a record of the file at `relative` under its own
/// identity: what a material's texture or a scene's prefab is found by.
inline bool referable(const char *relative) {
  const engine::core::AssetGuid guid = guid_of(relative);
  return engine::core::asset_guid_is_valid(guid) &&
         (engine::runtime::editor_asset_id(engine::core::AssetRef{guid, 0U}) !=
          0U);
}

/// The id the catalog has the mesh cooked from the model at `relative` by; 0
/// when it has none.
inline engine::content::AssetId mesh_id(const char *relative) {
  const engine::core::AssetGuid guid = guid_of(relative);
  return engine::core::asset_guid_is_valid(guid)
             ? engine::runtime::editor_asset_id(engine::core::AssetRef{
                   guid, engine::content::asset_local_id("mesh")})
             : 0U;
}

inline bool mesh_is_referable(const char *relative) {
  return mesh_id(relative) != 0U;
}

/// The path of the file called `name` that the editor keeps of the project for
/// its user, whether or not the project is open; empty when there is no folder
/// for it.
inline fs::path user_file(const char *name) {
  const bool open = engine::core::project_data_named();
  char folder[1024] = {};
  const bool found = (open || engine::core::set_project_data_root(g_project)) &&
                     engine::core::project_data_dir(folder, sizeof(folder));
  if (!open) {
    engine::core::clear_project_data_root();
  }
  return found ? fs::path(folder) / name : fs::path();
}

/// Removes what the editor keeps of which identity each of the project's files
/// had, so a copy made since it last looked is told from its original by
/// nothing, as one made on another machine. False when it is still there. The
/// project need not be open.
inline bool forget_identities() {
  const fs::path record = user_file("asset_identities.txt");
  std::error_code ec{};
  fs::remove(record, ec);
  return !record.empty() && !fs::exists(record, ec);
}

/// The Assets panel's row for the file at `relative`, or nullptr.
inline const engine::editor::AssetIndexEntry *listed(const char *relative) {
  return engine::editor::asset_index_find(
      (std::string("assets/") + relative).c_str());
}

/// How many parts the Assets panel shows under the model at `relative`.
inline std::size_t parts_of(const char *relative) {
  const engine::editor::AssetIndexEntry *model = listed(relative);
  return (model != nullptr) ? model->partCount : 0U;
}

/// The lines logged at `level` that hold `text` while one of these is alive.
/// What an engine's first frame says of the shaders in a build that cooks
/// none is left out: it is no news of the project's assets.
class LogWatch final {
public:
  LogWatch(engine::core::LogLevel level, const char *text)
      : m_level(level), m_text(text) {
    g_tests.check(engine::core::log_register_sink(&keep, this),
                  "watch the log");
  }
  ~LogWatch() { engine::core::log_unregister_sink(&keep, this); }
  LogWatch(const LogWatch &) = delete;
  LogWatch &operator=(const LogWatch &) = delete;

  std::size_t count() const { return m_lines.size(); }
  /// Whether the last of them holds `text`.
  bool says(const char *text) const {
    return !m_lines.empty() && (m_lines.back().find(text) != std::string::npos);
  }
  /// Whether the last of them is `text`.
  bool is(const char *text) const {
    return !m_lines.empty() && (m_lines.back() == text);
  }

private:
  static void keep(engine::core::LogLevel level, const char *channel,
                   const char *message, void *userData) noexcept {
    auto *self = static_cast<LogWatch *>(userData);
    const bool ofShaders = (std::strcmp(channel, "shader") == 0) ||
                           (std::strstr(message, "shader program") != nullptr);
    if ((level == self->m_level) && !ofShaders &&
        (std::strstr(message, self->m_text) != nullptr)) {
      self->m_lines.emplace_back(message);
    }
  }

  engine::core::LogLevel m_level;
  const char *m_text;
  std::vector<std::string> m_lines{};
};

/// What the editor's frame does for the project's assets.
inline void advance() {
  g_nowNs += 250ULL * 1000000ULL;
  engine::editor::update_project_assets(g_nowNs);
}

/// Runs a few frames, more than the editor waits before it looks again.
inline bool run_some_frames(engine::EnginePipeline &pipeline) {
  int frames = 0;
  return engine::tests::run_frames_until(pipeline, &advance,
                                         [&frames]() { return ++frames > 12; });
}

/// Runs frames until every import is done and no look at the folder is due.
inline bool settle(engine::EnginePipeline &pipeline) {
  return engine::tests::run_frames_until(pipeline, &advance, []() {
    const engine::editor::EditorSession &session = editor_session();
    return session.imports.idle() && session.reimport.idle() &&
           (session.assetRefresh.lookAtNs == 0U) &&
           !session.assetRefresh.asked && !session.assetRefresh.indexBehind;
  });
}

/// The editor's window gets the focus back, and what it finds is imported.
inline bool come_back(engine::EnginePipeline &pipeline) {
  engine::editor::look_for_asset_changes();
  return settle(pipeline);
}

/// Runs `line` on the console and returns its result.
inline engine::core::ConsoleResult run(const char *line) {
  engine::core::ConsoleResult result{};
  static_cast<void>(engine::core::console_execute(line, &result));
  return result;
}

/// Whether the console printed the line `text` since it held `from` lines.
inline bool printed_since(std::size_t from, const char *text) {
  char line[1200] = {};
  for (std::size_t i = from; i < engine::core::console_output_line_count();
       ++i) {
    if (engine::core::console_get_output_line(i, line, sizeof(line)) &&
        (std::strcmp(line, text) == 0)) {
      return true;
    }
  }
  return false;
}

/// Bootstraps the engine on the project, as the editor opens one, runs
/// `checks`, and closes it as the editor does.
inline void run_engine(void (*checks)(engine::EnginePipeline &pipeline)) {
  engine::runtime::EditorBridge bridge{};
  bridge.is_playing = &bridge_is_playing;
  bridge.is_paused = &bridge_is_paused;
  bridge.present_loading = &bridge_present_loading;
  engine::runtime::set_editor_bridge(&bridge);
  engine::EngineConfig config{};
  config.core.platform.headless = true;
  config.assetMount = "assets";
  config.assetRoot = g_project;
  const std::string engineRoot = engine::tests::engine_root_path();
  config.engineRoot = engineRoot.c_str();
  config.editorAssetRoot = g_project;
  config.editorScenePath = "editor_import_project_missing.scene";
  if (!engine::bootstrap(config)) {
    g_tests.fail("bootstrap");
  } else {
    engine::EnginePipeline pipeline;
    // What the models are placed in.
    const std::unique_ptr<engine::runtime::World> scene(
        new (std::nothrow) engine::runtime::World());
    engine::editor::editor_set_world(scene.get());
    if ((scene == nullptr) ||
        !engine::editor::register_asset_refresh_commands()) {
      g_tests.fail("register the commands");
    } else if (!pipeline.initialize(0U)) {
      g_tests.fail("initialize the pipeline");
    } else {
      checks(pipeline);
    }
    editor_session().reimport.finish(engine::editor::kReimportShutdownWaitNs);
    editor_session().imports.reset();
    editor_session().assetRefresh = engine::editor::AssetRefreshState{};
    editor_session().commandHistory.clear();
    engine::editor::editor_set_world(nullptr);
    engine::editor::asset_index_reset();
    pipeline.teardown();
    engine::shutdown();
  }
  engine::runtime::set_editor_bridge(nullptr);
}

} // namespace engine::tests::import_project

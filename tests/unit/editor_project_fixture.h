// A scratch project for the tests that draw the editor over files on disk:
// a folder of the suite's own with an assets folder in it, mounted, as the
// working directory; the asset service over an empty catalog and database;
// and a World for the editor to edit. All of it goes with the fixture.

#pragma once

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <new>
#include <string>
#include <system_error>

#include "engine/content/asset_catalog.h"
#include "engine/core/vfs.h"
#include "engine/editor/editor.h"
#include "engine/renderer/asset_database.h"
#include "engine/runtime/editor_asset_service.h"
#include "engine/runtime/editor_bridge.h"
#include "engine/runtime/service_registry.h"
#include "engine/runtime/world.h"

namespace engine::tests {

/// Writes `text` to `path`, a path from the working directory, making the
/// folders it is in; false when it could not be written whole.
inline bool write_file(const std::filesystem::path &path, const char *text) {
  std::error_code ec{};
  if (path.has_parent_path()) {
    std::filesystem::create_directories(path.parent_path(), ec);
  }
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << text;
  file.close();
  return !ec && !file.fail();
}

/// Writes an asset with an identity of its own at `path`: a file, and the
/// sidecar beside it whose GUID ends in the hexadecimal digit `last`.
inline bool write_asset(const char *path, char last) {
  char meta[128] = {};
  std::snprintf(meta, sizeof(meta),
                "{\"schemaVersion\":1,\"guid\":"
                "\"379c998f-6eb1-4d93-b620-eeca50ff108%c\"}",
                last);
  return write_file(path, "{}") &&
         write_file(std::string(path) + ".meta", meta);
}

/// One at a time, on the main thread. `folder` names the project's folder
/// under the working directory, which no other suite may use: suites run
/// side by side.
class ScratchProject final {
public:
  explicit ScratchProject(const char *folder) : m_folder(folder) {
    std::error_code ec{};
    m_previous = std::filesystem::current_path(ec);
    std::filesystem::remove_all(m_folder, ec);
    std::filesystem::create_directories(m_folder / "assets", ec);
    std::filesystem::current_path(m_folder, ec);
    m_ready = !ec && core::initialize_vfs() &&
              core::mount("assets", "assets") && (m_world != nullptr) &&
              (m_database != nullptr) && (m_catalog != nullptr);
    m_service.database = m_database.get();
    m_service.catalog = m_catalog.get();
    runtime::set_editor_asset_service(&m_service);
    editor::editor_set_world(m_world.get());
  }
  ScratchProject(const ScratchProject &) = delete;
  ScratchProject &operator=(const ScratchProject &) = delete;
  ~ScratchProject() {
    editor::editor_set_world(nullptr);
    runtime::set_editor_asset_service(nullptr);
    core::shutdown_vfs();
    std::error_code ec{};
    std::filesystem::current_path(m_previous, ec);
    std::filesystem::remove_all(m_previous / m_folder, ec);
  }

  /// False when a part of it could not be made.
  bool ready() const noexcept { return m_ready; }

  runtime::World &world() noexcept { return *m_world; }

private:
  std::filesystem::path m_folder;
  std::filesystem::path m_previous;
  std::unique_ptr<runtime::World> m_world{new (std::nothrow) runtime::World()};
  std::unique_ptr<renderer::AssetDatabase> m_database{
      new (std::nothrow) renderer::AssetDatabase()};
  std::unique_ptr<content::AssetCatalog> m_catalog{new (std::nothrow)
                                                       content::AssetCatalog()};
  runtime::EngineAssetDatabaseService m_service{};
  bool m_ready = false;
};

} // namespace engine::tests

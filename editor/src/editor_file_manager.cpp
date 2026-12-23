// Implements the "Show in File Manager" menu row (editor_file_manager.h).

#include "editor_file_manager.h"

#include "editor_facet_menus.h"
#include "editor_symbols.h"

#include "engine/core/platform.h"

#include <filesystem>
#include <system_error>

namespace engine::editor {

void show_in_file_manager_item(const char *path, bool enabled) noexcept {
  if (!menu_item(Symbol::Reveal, "Show in File Manager", nullptr, false,
                 enabled)) {
    return;
  }
  // The system takes no path relative to the editor's working folder.
  std::error_code ec{};
  std::filesystem::path folder = std::filesystem::absolute(path, ec);
  if (ec) {
    folder = path;
  }
  if (!std::filesystem::is_directory(folder, ec)) {
    folder = folder.parent_path();
  }
  static_cast<void>(core::platform_show_folder(folder.string().c_str()));
}

} // namespace engine::editor

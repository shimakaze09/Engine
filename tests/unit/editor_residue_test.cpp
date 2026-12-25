// Pins that reset_editor_session_residue, which shutdown_editor runs,
// returns every piece of editor state that outlives a world to its
// defaults: the content-browser asset index is dropped, the layout's
// refusal latch clears so the next session judges its own load, an action
// that waited for a field is dropped, and the picker, console and inspector
// view state start over. Headless: none of it needs a window or an ImGui
// backend.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include <imgui.h>

#include "../asset_root.h"
#include "../test_harness.h"
#include "../user_data_folder.h"
#include "editor_asset_index.h"
#include "editor_layout.h"
#include "editor_session.h"

namespace {

using namespace engine::editor;

bool write_file(const std::filesystem::path &path,
                const std::string &content) noexcept {
  std::FILE *file = nullptr;
#ifdef _WIN32
  if (fopen_s(&file, path.string().c_str(), "wb") != 0) {
    file = nullptr;
  }
#else
  file = std::fopen(path.string().c_str(), "wb");
#endif
  if (file == nullptr) {
    return false;
  }
  const std::size_t written =
      std::fwrite(content.data(), 1U, content.size(), file);
  std::fclose(file);
  return written == content.size();
}

constexpr const char *kProbeLayout = "[Window][Probe]\nPos=1,2\nSize=3,4\n\n";

} // namespace

/// Runs this executable or test program.
int main() {
  engine::tests::TestContext ctx;
  if (!engine::tests::enter_asset_root()) {
    std::printf("FAIL: assets not found\n");
    return 1;
  }

  // --- Asset index ---
  ctx.check(rebuild_asset_index(), "the asset index walks the bundled root");
  ctx.check(asset_index_built() && (asset_index_count() > 0U),
            "the index holds the bundled assets");
  AssetFilterCache listed{};
  static_cast<void>(refresh_asset_filter_cache(AssetFilterState{}, &listed));
  ctx.check(!refresh_asset_filter_cache(AssetFilterState{}, &listed) &&
                !listed.matches.empty(),
            "a cache of what it lists stays current");

  // --- Panel view state ---
  std::snprintf(editor_session().pickers.assetQuery,
                sizeof(editor_session().pickers.assetQuery), "%s", "barrel");
  editor_session().console.paused = true;
  editor_session().console.pausedEntryCount = 9U;
  editor_session().console.filter.showInfo = !ConsoleFilter{}.showInfo;
  std::snprintf(editor_session().inspector.addComponentFilter,
                sizeof(editor_session().inspector.addComponentFilter), "%s",
                "light");
  editor_session().actionAfterTyping = EditorAction::SaveScene;
  editor_session().typingEnded = true;

  // --- Layout refusal latch ---
  std::error_code ec{};
  const std::filesystem::path scratch =
      std::filesystem::temp_directory_path() / "engine_editor_residue_test";
  engine::tests::UserDataFolder user;
  ctx.check(user.use_empty(scratch) &&
                std::filesystem::create_directories(
                    engine::tests::user_data_dir(), ec) &&
                !ec,
            "scratch directory");
  char layoutPath[1024] = {};
  ctx.check(editor_layout_path(layoutPath, sizeof(layoutPath)),
            "layout path resolves");
  const std::string oversized(200U * 1024U, 'x');
  ctx.check(write_file(layoutPath, oversized), "plant an unreadable layout");

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  ctx.check(!editor_layout_load(), "the oversized layout is not restored");
  ImGui::LoadIniSettingsFromMemory(kProbeLayout, std::strlen(kProbeLayout));
  ctx.check(!editor_layout_save(), "saving is refused while latched");
  static_cast<void>(std::remove(layoutPath));
  ctx.check(!editor_layout_save(),
            "the refusal is the session's latch, not the stored file");

  // --- The reset ---
  reset_editor_session_residue();

  ctx.check(!asset_index_built() && (asset_index_count() == 0U),
            "the asset index is dropped");
  ctx.check(refresh_asset_filter_cache(AssetFilterState{}, &listed) &&
                listed.matches.empty(),
            "a cache of what it listed is made again, and holds nothing");
  ctx.check(editor_session().pickers.assetQuery[0] == '\0',
            "picker search text starts over");
  ctx.check(!editor_session().console.paused &&
                (editor_session().console.pausedEntryCount == 0U) &&
                (editor_session().console.filter.showInfo ==
                 ConsoleFilter{}.showInfo),
            "console view state starts over");
  ctx.check(editor_session().inspector.addComponentFilter[0] == '\0',
            "inspector search text starts over");
  ctx.check((editor_session().actionAfterTyping == EditorAction::Count) &&
                !editor_session().typingEnded,
            "an action that waited for a field does not reach the next "
            "session");
  ctx.check(editor_layout_save(), "the next session's save is judged afresh");
  ctx.check(std::filesystem::exists(layoutPath, ec) && !ec,
            "the fresh save reached the profile");

  ImGui::DestroyContext();
  std::filesystem::remove_all(scratch, ec);
  return ctx.finish("editor_residue");
}

// Regression for #321's fault-behavior change in editor_session.cpp: the
// content-browser state file is editor-settings data, and a stored file
// that exists but cannot round-trip through the loader (unreadable, or
// larger than the read buffer) must not be treated as a fresh profile —
// before this change, the next persist atomically committed defaults over
// the file the session had just failed to read. Absent stays the ordinary
// fresh-profile case and keeps persisting enabled. A stored key this build
// does not read is named in the log. The state belongs to the open project:
// its folder is stored relative to the asset root and restored only while
// it is still a folder inside it, and a second project opened after the
// first starts at its own root rather than at the first one's folder. Each
// case is somebody of its own who opens the same project, told apart by the
// per-user folder the state is stored below.

#include "editor_asset_index.h"
#include "editor_session.h"

#include "engine/core/logging.h"
#include "engine/core/project_data.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "../test_harness.h"
#include "../user_data_folder.h"

namespace {

engine::tests::TestContext g_tests;

void check(bool condition, const char *name) noexcept {
  g_tests.check(condition, name);
}

constexpr const char *kStateFileName = "editor_content_browser_state.json";

/// Writes `content` to the path, making its folder; false on any short
/// write. The open is guarded per CRT: the Windows lanes build with /W4
/// /WX, where a bare fopen is a deprecation error.
bool write_file(const std::filesystem::path &path, const std::string &content) {
  std::error_code ec{};
  std::filesystem::create_directories(path.parent_path(), ec);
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

int g_unreadKeyWarnings = 0;

/// Counts the Warnings that name the stored state's unread `futureKey`.
void note_unread_key(engine::core::LogLevel level, const char * /*channel*/,
                     const char *message, void * /*userData*/) noexcept {
  if ((level == engine::core::LogLevel::Warning) && (message != nullptr) &&
      (std::strstr(message, "'futureKey' is not read by this build") !=
       nullptr)) {
    ++g_unreadKeyWarnings;
  }
}

/// Reads the file's byte size; SIZE_MAX when absent/unreadable.
std::size_t stored_size(const std::filesystem::path &path) {
  std::error_code ec{};
  const std::uintmax_t size = std::filesystem::file_size(path, ec);
  return ec ? static_cast<std::size_t>(-1) : static_cast<std::size_t>(size);
}

/// Whoever the editor runs as.
engine::tests::UserDataFolder g_user;

/// The state file of the open project below the per-user folder now.
std::filesystem::path state_file() {
  char data[1024] = {};
  check(engine::core::project_data_dir(data, sizeof(data)),
        "the open project has a data directory");
  return std::filesystem::path(data) / kStateFileName;
}

/// Starts a session of the person whose per-user folder is `folder`, with a
/// fresh browser that has loaded nothing, and returns the file its state is
/// read from and stored in.
std::filesystem::path open_as(const std::filesystem::path &folder) {
  check(g_user.use(folder), "a per-user folder of the case's own");
  engine::editor::content_browser_state_reset();
  return state_file();
}

} // namespace

/// The folder the browser lists, as the asset index spells it.
std::string listed_folder() {
  return engine::editor::editor_session().contentBrowser.filter.folder;
}

/// Loads the state `content`, stored for the person at `folder`, into a
/// fresh browser and returns the folder it opens at.
std::string restore_from(const std::filesystem::path &folder,
                         const std::string &content) {
  if (!write_file(open_as(folder), content)) {
    return "<unwritten>";
  }
  engine::editor::content_browser_state_load_once();
  return listed_folder();
}

/// Project A browses a subfolder; project B, opened next in the same
/// editor, starts at its own root. Each keeps its state in its own
/// per-user project directory.
void check_projects_keep_their_own_folder(const std::filesystem::path &root) {
  namespace fs = std::filesystem;
  using namespace engine::editor;
  std::error_code ec{};
  const fs::path projectA = root / "project_a";
  const fs::path projectB = root / "project_b";
  check(fs::create_directories(projectA, ec) && !ec &&
            fs::create_directories(projectB, ec) && !ec,
        "create the two project roots");
  static_cast<void>(open_as(root / "two_projects"));

  check(engine::core::set_project_data_root(projectA.string().c_str()),
        "project A is open");
  content_browser_state_reset();
  content_browser_state_load_once();
  content_browser_navigate("assets/props");
  check(fs::exists(state_file(), ec) && !ec,
        "project A stores it in its own data directory");

  check(engine::core::set_project_data_root(projectB.string().c_str()),
        "project B is open");
  content_browser_state_reset();
  content_browser_state_load_once();
  check(listed_folder().empty(),
        "project B starts at its root, not at project A's folder");

  check(engine::core::set_project_data_root(projectA.string().c_str()),
        "project A is open again");
  content_browser_state_reset();
  content_browser_state_load_once();
  check(listed_folder() == "assets/props", "project A reopens its folder");
}

/// Runs this executable or test program.
int main() {
  namespace fs = std::filesystem;
  using namespace engine::editor;

  const fs::path root = fs::temp_directory_path() / "engine_cb_state_test";
  std::error_code ec{};
  fs::remove_all(root, ec);
  if (!fs::create_directories(root, ec) || ec) {
    std::fprintf(stderr, "FAIL: could not create test directory\n");
    return 1;
  }
  // The browser's asset root is the relative "assets" the editor defaults
  // to, so the test works inside its own directory.
  const fs::path previousDirectory = fs::current_path(ec);
  fs::current_path(root, ec);
  check(!ec && fs::create_directories("assets/props", ec) && !ec &&
            fs::create_directories("assets/sounds", ec) && !ec,
        "create the asset folders");
  check(engine::core::set_project_data_root(root.string().c_str()),
        "the project is open");

  // Fresh profile: no stored file, so load adopts defaults and persisting
  // stays enabled — a first session must still be able to store its state.
  const fs::path freshDir = root / "fresh";
  const fs::path freshFile = open_as(freshDir);
  content_browser_state_load_once();
  std::snprintf(editor_session().contentBrowser.filter.folder,
                sizeof(editor_session().contentBrowser.filter.folder), "%s",
                "assets/props");
  content_browser_state_persist();
  check(fs::exists(freshFile, ec) && !ec,
        "fresh profile persists a state file");

  // Round trip: a later session of the same person restores the folder.
  static_cast<void>(open_as(freshDir));
  content_browser_state_load_once();
  check(listed_folder() == "assets/props", "stored folder restored");

  // The folder is stored below the asset root, never as an OS path.
  {
    std::ifstream in(freshFile);
    std::string stored((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
    check(stored.find("\"folder\": \"props\"") != std::string::npos ||
              stored.find("\"folder\":\"props\"") != std::string::npos,
          "the folder is stored relative to the asset root");
  }

  // A stored folder is restored only while it is a folder inside the
  // asset root; otherwise the browser starts at the root.
  const fs::path checkedDir = root / "checked";
  check(restore_from(checkedDir, "{\"folder\":\"sounds\"}") == "assets/sounds",
        "a folder inside the root is restored");
  check(restore_from(checkedDir, "{\"folder\":\"gone\"}").empty(),
        "a folder that no longer exists starts at the root");
  check(restore_from(checkedDir, "{\"folder\":\"../props\"}").empty(),
        "a folder outside the root starts at the root");
  check(restore_from(checkedDir, "{\"folder\":\"/tmp\"}").empty(),
        "an absolute folder starts at the root");

  // A mask written before the type count was recorded covered nine types;
  // the types added since must come back visible, and a hidden legacy bit
  // must stay hidden.
  check(write_file(open_as(root / "legacy"),
                   "{\"folder\":\"props\",\"typeMask\":510}"),
        "write legacy state fixture");
  content_browser_state_load_once();
  check(editor_session().contentBrowser.filter.typeMask ==
            (kAssetKindMaskAll & ~1U),
        "a legacy mask keeps its hidden type and shows every newer type");

  // A key this build does not read is named, since the next save drops it.
  check(write_file(open_as(root / "newer"),
                   "{\"folder\":\"props\",\"futureKey\":1}"),
        "write a state with a key this build does not read");
  const bool sinkRegistered =
      engine::core::initialize_logging() &&
      engine::core::log_register_sink(&note_unread_key, nullptr);
  content_browser_state_load_once();
  check(sinkRegistered && (listed_folder() == "assets/props") &&
            (g_unreadKeyWarnings == 1),
        "the state loads, and the unread key is named once");
  engine::core::log_unregister_sink(&note_unread_key, nullptr);
  engine::core::shutdown_logging();

  // A mask written with the current width is taken as it is.
  {
    char stored[128] = {};
    std::snprintf(stored, sizeof(stored),
                  "{\"folder\":\"\",\"typeMask\":%u,\"typeMaskKinds\":%u}",
                  static_cast<unsigned>(kAssetKindMaskAll & ~2U),
                  static_cast<unsigned>(engine::content::kAssetTypeCount));
    check(write_file(open_as(root / "current"), stored),
          "write current-width state fixture");
  }
  content_browser_state_load_once();
  check(editor_session().contentBrowser.filter.typeMask ==
            (kAssetKindMaskAll & ~2U),
        "a current-width mask is restored exactly");

  // The fault case: a stored state file larger than the loader's fixed
  // buffer cannot round-trip, so the session must adopt defaults WITHOUT
  // ever committing them over the stored file. The oversized file stands in
  // for every fault class the reader reports (Unreadable takes the same
  // latch path) because it needs no permission tricks and holds under any
  // uid.
  const fs::path faultFile = open_as(root / "fault");
  const std::string oversized(4096U, 'x');
  check(write_file(faultFile, oversized), "write oversized state fixture");
  content_browser_state_load_once();

  std::snprintf(editor_session().contentBrowser.filter.folder,
                sizeof(editor_session().contentBrowser.filter.folder), "%s",
                "sounds");
  content_browser_state_persist();
  check(stored_size(faultFile) == oversized.size(),
        "persist after a failed load leaves the stored bytes untouched");

  // The refusal holds for the whole session, not just the first persist.
  content_browser_state_persist();
  check(stored_size(faultFile) == oversized.size(),
        "repeat persist still leaves the stored bytes untouched");

  // The next session, whose stored state is no fault, clears the latch.
  const fs::path recoveredFile = open_as(root / "recovery");
  content_browser_state_load_once();
  content_browser_state_persist();
  check(fs::exists(recoveredFile, ec) && !ec,
        "persisting resumes at a healthy location");

  check_projects_keep_their_own_folder(root);

  content_browser_state_reset();
  engine::core::clear_project_data_root();
  g_user.give_back();
  fs::current_path(previousDirectory, ec);
  fs::remove_all(root, ec);
  return g_tests.finish("editor content browser state tests");
}

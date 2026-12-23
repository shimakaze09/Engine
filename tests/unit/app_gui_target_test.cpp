// Verifies the editor application and the player are each built as the
// windowed applications a person sees on each desktop platform, from the
// targets' own build properties and the files they were built into. They
// run without a terminal: on Windows the GUI subsystem (WIN32_EXECUTABLE),
// on macOS an .app bundle (MACOSX_BUNDLE), and on Linux a desktop entry
// beside the binary with Terminal=false that starts it in its own
// directory. And they carry the engine's icon and a readable name where
// each platform looks for them: the executable's resources, the bundle's
// property list and Resources, and the desktop entry.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "../test_harness.h"

#if defined(ENGINE_PLATFORM_WIN64)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

/// One windowed executable's build properties.
struct GuiTarget final {
  const char *name;
  /// What a person sees it called.
  const char *displayName;
  /// The built executable.
  const char *file;
  int win32Executable;
  int macosxBundle;
  const char *desktopFile;
};

#if defined(ENGINE_PLATFORM_WIN64)
/// The bytes of the resource `id` of `type` in the executable at `path`;
/// empty when it has none.
std::string resource(const char *path, WORD id, LPCSTR type) {
  const HMODULE module = LoadLibraryExA(
      path, nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
  if (module == nullptr) {
    return {};
  }
  std::string bytes;
  const HRSRC found = FindResourceA(module, MAKEINTRESOURCEA(id), type);
  const HGLOBAL loaded =
      (found != nullptr) ? LoadResource(module, found) : nullptr;
  if (loaded != nullptr) {
    bytes.assign(static_cast<const char *>(LockResource(loaded)),
                 SizeofResource(module, found));
  }
  FreeLibrary(module);
  return bytes;
}

/// `text` as the UTF-16 a version resource holds.
std::string utf16(const char *text) {
  std::string wide;
  for (const char *c = text; *c != '\0'; ++c) {
    wide.push_back(*c);
    wide.push_back('\0');
  }
  return wide;
}
#else
std::string read_file(const std::filesystem::path &path) {
  std::ifstream stream(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(stream),
          std::istreambuf_iterator<char>()};
}
#endif

void check_gui_target(engine::tests::TestContext &t,
                      const GuiTarget &target) noexcept {
  char what[160] = {};
#if defined(ENGINE_PLATFORM_WIN64)
  std::snprintf(what, sizeof(what), "%s links for the Windows GUI subsystem",
                target.name);
  t.check(target.win32Executable == 1, what);
  // The group's header is a reserved word, the kind (1, an icon) and how
  // many sizes it lists.
  const std::string icon = resource(target.file, 1, RT_GROUP_ICON);
  std::snprintf(what, sizeof(what), "%s carries the icon at its nine sizes",
                target.name);
  t.check((icon.size() >= 6U) && (icon[2] == 1) && (icon[4] == 9), what);
  std::snprintf(what, sizeof(what), "%s is described to Windows as %s",
                target.name, target.displayName);
  t.check(
      resource(target.file, 1, RT_VERSION).find(utf16(target.displayName)) !=
          std::string::npos,
      what);
#elif defined(ENGINE_PLATFORM_MACOS)
  std::snprintf(what, sizeof(what), "%s is built as an .app bundle",
                target.name);
  t.check(target.macosxBundle == 1, what);
  // The executable is Contents/MacOS/<name>.
  const std::filesystem::path contents =
      std::filesystem::path(target.file).parent_path().parent_path();
  const std::string plist = read_file(contents / "Info.plist");
  std::snprintf(what, sizeof(what), "%s's bundle names the engine's icon",
                target.name);
  t.check((plist.find("<string>engine.icns</string>") != std::string::npos) &&
              (read_file(contents / "Resources" / "engine.icns")
                   .rfind("icns", 0U) == 0U),
          what);
  std::snprintf(what, sizeof(what), "%s's bundle is called %s", target.name,
                target.displayName);
  t.check(plist.find("<string>" + std::string(target.displayName) +
                     "</string>") != std::string::npos,
          what);
#elif defined(ENGINE_PLATFORM_LINUX)
  const std::string entry = read_file(target.desktopFile);
  std::snprintf(what, sizeof(what),
                "a desktop entry beside %s describes an application that "
                "runs without a terminal in its own directory",
                target.name);
  t.check(!entry.empty() &&
              (entry.find("Type=Application\n") != std::string::npos) &&
              (entry.find("Terminal=false\n") != std::string::npos) &&
              (entry.find("Path=") != std::string::npos),
          what);
  const std::string key = "\nIcon=";
  const std::size_t at = entry.find(key);
  const std::string icon =
      (at == std::string::npos)
          ? std::string()
          : entry.substr(at + key.size(),
                         entry.find('\n', at + key.size()) - at - key.size());
  std::snprintf(what, sizeof(what), "%s's desktop entry names the icon's file",
                target.name);
  t.check(!icon.empty() && (read_file(icon).rfind("\x89PNG", 0U) == 0U), what);
  std::snprintf(what, sizeof(what), "%s's desktop entry calls it %s",
                target.name, target.displayName);
  t.check(entry.find("Name=" + std::string(target.displayName) + "\n") !=
              std::string::npos,
          what);
#else
  static_cast<void>(t);
  static_cast<void>(target);
  static_cast<void>(what);
#endif
}

} // namespace

int main() {
  engine::tests::TestContext t;
  check_gui_target(t, GuiTarget{"engine_editor_app", "Engine Editor",
                                ENGINE_APP_FILE, ENGINE_APP_WIN32_EXECUTABLE,
                                ENGINE_APP_MACOSX_BUNDLE,
                                ENGINE_APP_DESKTOP_FILE});
  check_gui_target(
      t, GuiTarget{"engine_player", "Engine Player", ENGINE_PLAYER_FILE,
                   ENGINE_PLAYER_WIN32_EXECUTABLE, ENGINE_PLAYER_MACOSX_BUNDLE,
                   ENGINE_PLAYER_DESKTOP_FILE});
  return t.finish("app_gui_target");
}

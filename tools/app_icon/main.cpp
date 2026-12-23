// Writes the engine's icon to the file named on the command line, in the
// format its extension names: .ico for a Windows executable, .icns for a
// macOS bundle, .png for a Linux desktop entry. The build runs it for the
// platform it builds for. Exit code 0 once the file is written; 1, after
// saying why, when it is not.

#include "icon_files.h"

#include "engine/core/atomic_file.h"

#include <cstdio>
#include <string_view>

namespace {

/// The PNG's size: a launcher scales it down to its own.
constexpr int kPngSide = 256;

/// The icon in the format `path` ends in; empty when it ends in none of
/// them.
std::vector<std::uint8_t> icon_for(std::string_view path) {
  if (path.ends_with(".ico")) {
    return engine::tools::app_icon_ico();
  }
  if (path.ends_with(".icns")) {
    return engine::tools::app_icon_icns();
  }
  if (path.ends_with(".png")) {
    return engine::tools::app_icon_png(kPngSide, 0.0F);
  }
  return {};
}

} // namespace

/// Runs this executable or test program.
int main(int argc, char **argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: engine_app_icon <file.ico|.icns|.png>\n");
    return 1;
  }
  const std::vector<std::uint8_t> file = icon_for(argv[1]);
  if (file.empty()) {
    std::fprintf(stderr, "engine_app_icon: %s: not an .ico, .icns or .png\n",
                 argv[1]);
    return 1;
  }
  if (!engine::core::atomic_write_file(argv[1], file.data(), file.size())) {
    std::fprintf(stderr, "engine_app_icon: could not write %s\n", argv[1]);
    return 1;
  }
  return 0;
}

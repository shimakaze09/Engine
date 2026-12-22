// The desktop around the window: the folder the user keeps documents in,
// and a folder shown in the system's file manager.

#include "engine/core/platform.h"

#include "engine/core/logging.h"
#include "platform_internal.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstring>

namespace engine::core {

namespace platform_detail {

bool file_url(const char *path, char *out, std::size_t capacity) noexcept {
  constexpr const char kScheme[] = "file://";
  constexpr std::size_t kSchemeLength = sizeof(kScheme) - 1U;
  if (!validate_path_output(out, capacity) || (path == nullptr) ||
      (path[0] != '/') || (capacity <= kSchemeLength)) {
    return false;
  }
  std::memcpy(out, kScheme, sizeof(kScheme));
  std::size_t length = kSchemeLength;
  constexpr const char kHex[] = "0123456789ABCDEF";
  for (const char *c = path; *c != '\0'; ++c) {
    const auto byte = static_cast<unsigned char>(*c);
    const bool plain = ((byte >= 'a') && (byte <= 'z')) ||
                       ((byte >= 'A') && (byte <= 'Z')) ||
                       ((byte >= '0') && (byte <= '9')) ||
                       (std::strchr("/-._~", byte) != nullptr);
    const std::size_t needed = plain ? 1U : 3U;
    if ((length + needed) >= capacity) {
      out[0] = '\0';
      return false;
    }
    if (plain) {
      out[length] = *c;
    } else {
      out[length] = '%';
      out[length + 1U] = kHex[byte >> 4U];
      out[length + 2U] = kHex[byte & 0xFU];
    }
    length += needed;
  }
  out[length] = '\0';
  return true;
}

} // namespace platform_detail

namespace {

using platform_detail::kPlatformPathMax;

/// Logs why the folder at `path` was not shown.
void log_not_shown(const char *path, const char *why) noexcept {
  char message[kPlatformPathMax + 128U] = {};
  std::snprintf(message, sizeof(message), "cannot show folder %s: %s", path,
                why);
  log_message(LogLevel::Warning, "platform", message);
}

/// What SDL_OpenURL is given to open the folder at `path`. Windows' shell
/// takes the path itself, and reads the escaped bytes of a file URL in the
/// machine's code page, which would lose other scripts; macOS takes only a
/// URL, and a Linux desktop's portal expects one.
bool folder_address(const char *path, char *out,
                    std::size_t capacity) noexcept {
#if defined(_WIN32)
  return platform_detail::copy_normalized_path(path, out, capacity);
#else
  return platform_detail::file_url(path, out, capacity);
#endif
}

} // namespace

bool platform_get_documents_dir(char *outBuffer,
                                std::size_t bufferCapacity) noexcept {
  // SDL owns the returned string; it must not be freed.
  return platform_detail::copy_normalized_path(
      SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS), outBuffer, bufferCapacity);
}

bool platform_show_folder(const char *path) noexcept {
  if ((path == nullptr) || (path[0] == '\0') || platform_unattended()) {
    return false;
  }
  // Checked first: the system would run a program or open a document that
  // stood at this path.
  SDL_PathInfo info{};
  if (!SDL_GetPathInfo(path, &info) || (info.type != SDL_PATHTYPE_DIRECTORY)) {
    log_not_shown(path, "it is not a folder");
    return false;
  }
  char address[(kPlatformPathMax * 3U) + 8U] = {};
  if (!folder_address(path, address, sizeof(address))) {
    log_not_shown(path, "its path is not one the system can be given");
    return false;
  }
  if (!SDL_OpenURL(address)) {
    log_not_shown(path, SDL_GetError());
    return false;
  }
  return true;
}

} // namespace engine::core

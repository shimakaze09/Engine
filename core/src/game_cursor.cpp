// Holds the game's cursor request and applies it when the game has focus;
// see engine/core/game_cursor.h. Two words of state, main thread only.

#include "engine/core/game_cursor.h"

#include <array>
#include <cstring>

namespace engine::core {
namespace {

CursorMode g_requested = CursorMode::Visible;
/// What apply_game_cursor_mode last asked the platform for. Starts at
/// Visible, which is where the platform starts too.
CursorMode g_applied = CursorMode::Visible;

struct CursorModeName final {
  CursorMode mode;
  const char *name;
};

constexpr std::array<CursorModeName, 4> kCursorModeNames = {{
    {CursorMode::Visible, "visible"},
    {CursorMode::Hidden, "hidden"},
    {CursorMode::Confined, "confined"},
    {CursorMode::Captured, "captured"},
}};

} // namespace

void set_game_cursor_mode(CursorMode mode) noexcept { g_requested = mode; }

CursorMode game_cursor_mode() noexcept { return g_requested; }

void apply_game_cursor_mode(bool gameHasFocus) noexcept {
  const CursorMode wanted = gameHasFocus ? g_requested : CursorMode::Visible;
  if (wanted == g_applied) {
    return;
  }
  g_applied = wanted;
  static_cast<void>(platform_set_cursor_mode(wanted));
}

void release_game_cursor() noexcept {
  g_requested = CursorMode::Visible;
  apply_game_cursor_mode(false);
}

bool parse_cursor_mode(const char *name, CursorMode *out) noexcept {
  if ((name == nullptr) || (out == nullptr)) {
    return false;
  }
  for (const CursorModeName &entry : kCursorModeNames) {
    if (std::strcmp(entry.name, name) == 0) {
      *out = entry.mode;
      return true;
    }
  }
  return false;
}

const char *cursor_mode_name(CursorMode mode) noexcept {
  for (const CursorModeName &entry : kCursorModeNames) {
    if (entry.mode == mode) {
      return entry.name;
    }
  }
  return kCursorModeNames[0].name;
}

} // namespace engine::core

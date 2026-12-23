// Declares the writers of the icon files each desktop platform reads from
// an application: Windows' .ico, macOS's .icns and the PNG a freedesktop
// desktop entry names. Each holds the engine's icon
// (engine/core/app_icon.h) drawn at every size its platform shows.

#pragma once

#include <cstdint>
#include <vector>

namespace engine::tools {

/// The icon as a PNG `side` pixels square, with `margin` of it clear
/// around the tile. Empty when the side or margin is out of range or the
/// encoder fails.
std::vector<std::uint8_t> app_icon_png(int side, float margin);

/// The icon as a Windows icon file: the sizes the title bar, the taskbar
/// and Explorer ask for at 100 to 400% display scale. Every size below 256
/// is a bitmap, which each reader of the format takes; 256 is a PNG, as
/// Windows expects of it. Empty when a size fails.
std::vector<std::uint8_t> app_icon_ico();

/// The icon as a macOS icon file: 16 to 512 points at both pixel
/// densities, the tile inside the margin Apple's icon grid leaves. Empty
/// when a size fails.
std::vector<std::uint8_t> app_icon_icns();

} // namespace engine::tools
